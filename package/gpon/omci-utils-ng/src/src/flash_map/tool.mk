# SPDX-License-Identifier: GPL-2.0-only
# src/flash_map/tool.mk — `omng flash_map show|copy|layout|backup|preinit|status`: the GPON › Flash page's flash map and its jobs
# (W950; fm.h; document STATUS_SCHEMA.md §38; record port_scoping/a4_specs/W950_flash_backend.md). Included by the top Makefile;
# it only appends to TOOL_BINS / TOOL_TESTS. The applet is linked into omng by src/omng/tool.mk (OMNG_SRC_flash_map).
#
#   build/*/fm_test            unit tests of fm_core.c (host ASan/UBSan + MIPS under qemu): the layout grammar on the spare's and
#                              the live unit's env dumps, every unsupported variable, compose, the decisions, the JFFS2 image's
#                              node format, the stash, the marker, the tar header
#   build/mips/flash_map.sbx   TEST ONLY: flash_map.c with -DFM_SANDBOX — the program over a FILE flash (NOR semantics, the env in
#                              it), ./sbin/sysupgrade, faults and power cuts from ./fm_faults
#   make test-flash_map        unit + fm_sbx.py: copy-over, grow, shrink (both preinit starts), the single conversion and back,
#                              the factory layout, backup (tar, raw, sums, plan); refusals; a POWER CUT after every operation of
#                              every write path (U-Boot's choice recomputed from the flash file: a bootable, intact slot each time);
#                              the one-slot sandbox for flash_test / slot_verify / config_onu's checks
#   make test-flash_map-jffs2  the JFFS2 settings image against OpenWrt's own mtd jffs2.c (package/system/mtd), byte for byte,
#                              both built for MIPS and run under qemu over the same archives
#   make test-flash_map-rpc    fm_rpc.py: luci.gpon's FLASH-MAP block in the target ucode under qemu with a stub applet
#   make test-flash_map-mutants  (in MUTANT_TESTS) fm_mutate.py: each mutant must make a NAMED check fail; then fm_rpc.py --mutants
#                              (the plugin's FLASH-MAP block and slot_switch — its mutants ran in no target until W1039)
.DEFAULT_GOAL := all

FM_DIR  := src/flash_map
OMNG_SRC_flash_map := $(FM_DIR)/flash_map.c $(FM_DIR)/fm_core.c $(FM_DIR)/fm_models.c
OMNG_FL_flash_map  := -DFLASH_MAP_MTD_WRITE=1
FM_INC  := -I$(FM_DIR) -Isrc/config_onu -Isrc/flash_health -Isrc/common
FM_WORK ?= $(abspath $(SCRATCH))/flash_map
FM_SBX_SRC := $(OMNG_SRC_flash_map) src/config_onu/co_uboot.c src/common/omng_board.c src/common/omng_status.c src/common/omng_env.c src/common/omng_unitsnap.c src/common/omng_release.c
# OpenWrt's mtd (the reference of the JFFS2 settings image)
FM_MTD_SRC ?= $(BIG)/openwrt-build/openwrt/package/system/mtd/src

$(BH)/fm_test: $(FM_DIR)/test/fm_test.c $(FM_DIR)/fm_core.c src/config_onu/co_uboot.c src/common/omng_board.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(FM_INC) -o $@ $< $(FM_DIR)/fm_core.c src/config_onu/co_uboot.c src/common/omng_board.c $(PURE_SRC)
$(BM)/fm_test: $(FM_DIR)/test/fm_test.c $(FM_DIR)/fm_core.c src/config_onu/co_uboot.c src/common/omng_board.c $(BM)/libng.a
	$(CC) $(STATICFL) $(FM_INC) $(LDSTATIC) -o $@ $< $(FM_DIR)/fm_core.c src/config_onu/co_uboot.c src/common/omng_board.c $(BM)/libng.a
$(BM)/flash_map.sbx: $(FM_SBX_SRC) $(BM)/libng.a
	$(CC) $(STATICFL) $(FM_INC) -DFM_SANDBOX -DOMNG_ENVSAFE_TEST_HOOKS $(LDSTATIC) -o $@ $(FM_SBX_SRC) $(BM)/libng.a
# the JFFS2 reference: mtd's jffs2.c + crc32.c with a harness standing in for mtd.c (fm_jffs2_ref.c), and fm_core's generator
# (its sources by name, never $^: the compiler's dependency files add the headers to the prerequisites)
FM_JFFS2_REF_SRC := $(FM_DIR)/test/fm_jffs2_ref.c $(FM_MTD_SRC)/jffs2.c $(FM_MTD_SRC)/crc32.c
$(BM)/fm_jffs2_ref: $(FM_JFFS2_REF_SRC)
	$(CC) -std=gnu11 -Os -mips32r2 -msoft-float -EB -static -w -I$(FM_MTD_SRC) -o $@ $(FM_JFFS2_REF_SRC)
$(BM)/fm_jffs2_ours: $(FM_DIR)/test/fm_jffs2_ours.c $(FM_DIR)/fm_core.c src/config_onu/co_uboot.c src/common/omng_board.c $(BM)/libng.a
	$(CC) $(STATICFL) $(FM_INC) $(LDSTATIC) -o $@ $< $(FM_DIR)/fm_core.c src/config_onu/co_uboot.c src/common/omng_board.c $(BM)/libng.a

TOOL_BINS  += $(BH)/fm_test $(BM)/fm_test $(BM)/flash_map.sbx
TOOL_TESTS += test-flash_map

.PHONY: test-flash_map test-flash_map-unit test-flash_map-sbx test-flash_map-jffs2 test-flash_map-rpc test-flash_map-mutants
test-flash_map: test-flash_map-unit test-flash_map-sbx test-flash_map-jffs2 test-flash_map-rpc
test-flash_map-unit: $(BH)/fm_test $(BM)/fm_test
	$(BH)/fm_test --spare-env $(SPARE_ENV) --live-env $(BIG)/device_backup/mtd1_uboot_env.bin
	$(QEMU) $(BM)/fm_test
test-flash_map-sbx: $(BM)/flash_map.sbx $(BM)/flash_test.sbx $(BM)/slot_verify.sbx | $(SCRATCH)
	d=$(FM_WORK).sbx.$$$$; python3 $(FM_DIR)/test/fm_sbx.py --sbx $(abspath $(BM))/flash_map.sbx \
	        --ft-sbx $(abspath $(BM))/flash_test.sbx --qemu $(QEMU) --work $$d; \
	rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-flash_map-jffs2: $(BM)/fm_jffs2_ref $(BM)/fm_jffs2_ours | $(SCRATCH)
	d=$(FM_WORK).jffs2.$$$$; python3 $(FM_DIR)/test/fm_jffs2.py --ref $(abspath $(BM))/fm_jffs2_ref \
	        --ours $(abspath $(BM))/fm_jffs2_ours --qemu $(QEMU) --work $$d; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-flash_map-rpc:
	d=$(FM_WORK).rpc.$$$$; python3 $(FM_DIR)/test/fm_rpc.py --plugin $(FH_LUCI_PLUGIN) --acl $(FH_LUCI_ACL) \
	        --root $(FH_UCODE_ROOT) --qemu $(QEMU) --work $$d; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-flash_map-mutants: $(BH)/fm_test $(BM)/libng.a | $(SCRATCH)
	d=$(FM_WORK).mut.$$$$; python3 $(FM_DIR)/test/fm_mutate.py --top $(abspath .) --work $$d --qemu $(QEMU) \
	        --ft-sbx $(abspath $(BM))/flash_test.sbx --spare-env $(SPARE_ENV) && \
	python3 $(FM_DIR)/test/fm_rpc.py --plugin $(FH_LUCI_PLUGIN) --acl $(FH_LUCI_ACL) --root $(FH_UCODE_ROOT) \
	        --qemu $(QEMU) --work $$d/rpc --mutants; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
