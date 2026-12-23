# SPDX-License-Identifier: GPL-2.0-only
# src/omng/tool.mk — THE program: /usr/sbin/omng, every tool as an applet (TASKS #492, DESIGN_OMNG_492.md §3, DECISIONS D29).
# Included by the top Makefile (it appends to TOOL_BINS / TOOL_TESTS only).
#
#   build/mips/omng          the static musl multi-call binary the image ships (stripped); omng.full keeps the symbols
#   build/mips/<applet>      a symlink to omng — the name every test and every caller uses; `omng <applet> …` works too;
#                            <applet>.full -> omng.full for the gates that read an unstripped program (strings, symbols)
#   make test-omng           the dispatch test (every applet by its name and as `omng <applet>`, an unknown name rc 2 + usage, --help rc 0 — W855)
#                            and the link-shape gate (static, no INTERP/DYNAMIC, exactly the applets below, no applet symbol
#                            leaking into another)
#
# How applets stay apart: each applet's sources are compiled with -Dmain=omng_<applet>_main (src/omng/applet.h is its
# prototype), partially linked (ld -r) and every global except that main is made LOCAL (objcopy --keep-global-symbol) — so
# two applets may define the same global name. A module several applets use (OMNG_SHARED) is compiled once and linked once.
# An applet's files are ONE list, OMNG_SRC_<applet> (+ OMNG_FL_<applet>, its flags), defined in its own directory's
# tool.mk — the top Makefile reads this file after every other tool.mk, so the lists exist when the rules below are made —
# and that tool.mk's standalone / sandbox / mutant builds derive from it (W917, #658 F-R; omci_hook's is src/omci_hook/tool.mk
# since TASKS #672 deleted src/vlan_me/). A missing file is an undefined symbol at the omng link (loud); an applet with no list stops
# make at once (below).
.DEFAULT_GOAL := all

OMNG_DIR     := src/omng
OMNG_APPLETS := config_onu monitor sfp_i2c omci_pipe ocal_pipe omci_trace
OMNG_INC     := -Isrc/common -Isrc/pipes -Isrc/config_onu -Isrc/monitor -Isrc/sfp_i2c -Isrc/trace \
                -Isrc/omci_ngd -Isrc/top
# the goi engine (W845): `optic config_apply` and ocal's ocal_optic_drv_init run the same calibration engine — optic_cal.c
# with goi_decode's key model and config_onu's archive parser — so it is ONE shared copy. config_onu, goi_decode,
# goi_normalise and unit_env link the same copy (W867: until then config_onu, goi_decode and goi_normalise each linked a
# sealed copy of these files — 4 copies of co_goi.c, 3 of gd_core.c; their objects were byte-identical to the shared ones,
# disassembly + relocations + every section, because no file here reads a per-applet -D switch: CONFIG_ONU_MTD_WRITE acts
# in co_sys.h's includers only).
OMNG_GOI_ENGINE := src/optic/optic_cal.c src/goi_decode/gd_core.c src/goi_decode/gd_fields.c \
                   src/config_onu/co_goi.c src/config_onu/co_goirec.c src/config_onu/co_inflate.c src/config_onu/co_pure.c \
                   src/common/omng_board.c src/common/omng_board_sys.c
# the flash readers (W852, the r660 integration): slot_inspect and slot_verify read a slot through ONE copy of slot_inspect's
# decoders (uImage, squashfs, EROFS, the package list, xz/LZMA); flash_health, flash_test and slot_verify read the flash part's
# debugfs door through ONE copy of flash_health's parser; flash_test and slot_verify map the slots through ONE copy of
# flash_test's PURE layer; uboot_inspect and stick_id fingerprint U-Boot through ONE copy of uboot_inspect's core. Each was a
# sealed copy per applet until W852 (W840 measured slot_verify's duplicate decoders at ~45 KB raw).
# None of these files has a per-applet -D switch (the MTD write switches act in flash_test.c / omng_env.h only).
# THE RULE (W867): a module two applets link is in OMNG_SHARED, never in two OMNG_SRC_<applet> lists — a sealed copy is the
# same bytes twice (gc-sections cannot see that two copies are one). Sealing is for a file compiled DIFFERENTLY per applet
# (a -D switch it reads); `port_scoping/scripts/bin_account.py omng.full=<-g twin>@<map> --dups` lists any copy that crept back.
# W867 moved the last sealed copies here: config_onu's U-Boot page model (config_onu + unit_env), qos_hw's reply parsers and
# the driver handle (qos_hw + vlan_hw), the recorder's decoder (omci_trace; omci_rules's too until TASKS #672), otop's helpers
# (otop + gtop).
OMNG_SEALED_TO_SHARED := src/config_onu/co_uboot.c src/qos_hw/qh.c src/qos_hw/qh_main.c src/omci_ngd/ngd_drv.c src/omci_ngd/ngd_live.c \
                         src/trace/trace_dec.c src/otop/otop_common.c
OMNG_FLASH_READERS := $(addprefix src/slot_inspect/,si_core.c si_sqfs.c si_erofs.c si_pkg.c si_xz.c si_zstd.c) \
                      src/flash_health/fh_core.c src/flash_test/ft_core.c \
                      src/uboot_inspect/ui_core.c src/uboot_inspect/ui_hash.c
OMNG_SHARED  := src/common/omng_soe.c src/common/omng_gpio.c src/common/gpon_keys.c src/common/gpon_keys_table.c src/common/gpon_keys_tsv.c src/common/gpon_keys_facts.c src/common/omng_service.c src/common/omng_prof_rows.c src/common/omng_draft.c src/common/omng_intent.c src/common/omng_status.c src/common/omng_reboot.c src/common/omng_line.c src/common/omng_env.c src/common/omng_envdoc.c src/common/omng_unitsnap.c src/common/omng_release.c src/common/omng_cmdline.c src/pipes/pipe_client.c src/pipes/pipe_cli.c src/pipes/omci_cli_call.c src/sfp_i2c/sfp_img.c \
                src/common/omng_ubus.c src/common/omng_fwzone.c src/common/omng_fwzone_sys.c \
                src/top/top_core.c \
                $(OMNG_GOI_ENGINE) $(OMNG_FLASH_READERS) $(OMNG_SEALED_TO_SHARED) $(SFP_OMNG_SHARED) $(SID_OMNG_SHARED)
# per-file flags of a shared module, OMNG_SH_FL_<basename> (TASKS #663, W938: the sfp_i2c files, src/sfp_i2c/tool.mk) — a switch
# that is the SAME for every applet linking the file; a switch that differs per applet still means a sealed copy (sealed_check.py)

# (omci_hook: its list is in src/omci_hook/tool.mk since TASKS #672 — src/vlan_me/tool.mk's since W914)
# TASKS #498 phase 5: `omng qos_hw`, the GPE QoS read-back (src/qos_hw/tool.mk; qh.c, ngd_drv.c, ngd_live.c: OMNG_SEALED_TO_SHARED,
# one copy with vlan_hw's since W867)
OMNG_APPLETS              += qos_hw
OMNG_INC                  += -Isrc/qos_hw
# TASKS #542 (W642): `omng vlan_hw`, the GPE's VLAN tables read back (src/vlan_hw/tool.mk; qos_hw's reply parsers and the
# driver handle: OMNG_SEALED_TO_SHARED)
OMNG_APPLETS              += vlan_hw
OMNG_INC                  += -Isrc/vlan_hw
# TASKS #498 phase 4: `omng slot_inspect <mtd>`, what is on a flash slot (src/slot_inspect/tool.mk; xz-embedded vendored in
# src/slot_inspect/xz-embedded/, compiled through si_xz.c)
OMNG_APPLETS              += slot_inspect
OMNG_INC                  += -Isrc/slot_inspect -Isrc/slot_inspect/xz-embedded
# TASKS #531 item 16: `omng uboot_inspect [<device>]`, what U-Boot is on the unit (src/uboot_inspect/tool.mk; read-only).
# ui_core.c + ui_hash.c are shared with stick_id (OMNG_SHARED, W852)
OMNG_APPLETS              += uboot_inspect
OMNG_INC                  += -Isrc/uboot_inspect
# W840 (TASKS #638 steps 5-6): `omng flash_test plan|run|status` — erase and pattern-test the FREE slot, retire a failing slot
# (src/flash_test/tool.mk; it writes the free slot's mtd and two env variables through omng_env.c: FLASH_TEST_MTD_WRITE=1)
# — and `omng slot_verify`, a read-only check of either slot (src/slot_verify/tool.mk). Their flash-map layer, slot_inspect's
# decoders and flash_health's door parser are OMNG_FLASH_READERS (one shared copy each, W852)
OMNG_APPLETS              += flash_test
OMNG_INC                  += -Isrc/flash_test
OMNG_APPLETS              += slot_verify
OMNG_INC                  += -Isrc/slot_verify
# W950: `omng flash_map show|copy|layout|backup|preinit|status` — the GPON › Flash page's flash map and its jobs: copy the running
# firmware with its settings to the other slot, the full backup as a tar stream, the image0 / image1 boundary and the single-slot
# layout (src/flash_map/tool.mk; it writes the other slot, rootfs_data in preinit and the env's slot variables through
# omng_env.c: FLASH_MAP_MTD_WRITE=1). co_uboot.c (the templates, the validator, the slot checker) is OMNG_SHARED
OMNG_APPLETS              += flash_map
OMNG_INC                  += -Isrc/flash_map
# TASKS #640 (W847): `omng stick_id [--json]`, which FALC ON SFP stick this is — board family, EEPROM variant, maker history
# (src/stick_id/tool.mk; read-only). uboot_inspect's core (S1, the U-Boot fingerprint) is shared with uboot_inspect; sfp_img.c
# (the A0h image codec, for the EEPROM text) is OMNG_SHARED
OMNG_APPLETS              += stick_id
OMNG_INC                  += -Isrc/stick_id
# TASKS #543 (W637): `omng reboot_unit --why TEXT`, the ONE reboot mechanism (src/common/omng_reboot.h) for luci.gpon and the
# shell (src/reboot_unit/tool.mk); monitor, config_onu and sfp_i2c reach the same shared module directly
OMNG_APPLETS              += reboot_unit
# W1451 FWC: `omng olt_image follow [--wait] | sink`, an OLT-pushed image out of the module while it arrives (src/olt_image/tool.mk)
OMNG_APPLETS              += olt_image
# TASKS #520: `omng mib …`, the MIB viewer's producer — the applet execs the ucode CLI /usr/bin/omci_mib (src/mib/tool.mk)
OMNG_APPLETS              += mib
# TASKS #539: `omng goi_decode`, the goi_config calibration decoded as stock optic config_apply consumes it
# (src/goi_decode/tool.mk; the key model and config_onu's archive parser: OMNG_GOI_ENGINE's shared copy since W867)
OMNG_APPLETS              += goi_decode
OMNG_INC                  += -Isrc/goi_decode
# TASKS #544 (W645): `omng goi_normalise --plan/--overlay`, the P0/P1 normaliser's plan for a person and the tools (goi_decode's
# parser and plan, gd_norm: OMNG_GOI_ENGINE's shared copy since W867; the boot applies it in process since W908 — no --bind)
OMNG_APPLETS              += goi_normalise

# TASKS #593 (W769): `omng us_grant`, the upstream the OLT grants — OCTRLG's counters over a short window, read-only
# (src/us_grant/tool.mk)
OMNG_APPLETS              += us_grant
OMNG_INC                  += -Isrc/us_grant

# TASKS #604 (W779): `omng mgmt_probe`, does the management-VLAN IP-host path work and, if not, which side is at fault —
# read-only, over the `host` netdev counters + PLOAM state + the lease (src/mgmt_probe/tool.mk)
OMNG_APPLETS              += mgmt_probe
OMNG_INC                  += -Isrc/mgmt_probe

# TASKS #607 item 2: `omng flash_health`, the flash part's own health registers (ECC status per 16-byte unit, error latches,
# status registers, unique ID) through the kernel's read-only debugfs door, patch 918 (src/flash_health/tool.mk)
OMNG_APPLETS              += flash_health
OMNG_INC                  += -Isrc/flash_health

# W841 (TASKS #639): `omng unit_env snapshot|plan|restore` — the unit snapshot (src/common/omng_unitsnap.c, shared: every env
# writer's write-through) and the restore engine (src/unit_env/tool.mk); it reuses config_onu's PURE U-Boot page model, LCT and
# calibration parsers (co_pure.c / co_goi.c / co_inflate.c are OMNG_GOI_ENGINE's shared copies since the r660 integration, W852;
# co_uboot.c is OMNG_SEALED_TO_SHARED since W867). UNIT_ENV_MTD_WRITE=1: it writes the env (omng_env.h's MTD guard still applies)
OMNG_APPLETS              += unit_env
OMNG_INC                  += -Isrc/unit_env

# (TASKS #610 / #618, 2026-10-15: the `omci_usock_server` applet — #589's musl copy of the vendor root-command server on
# /tmp/omci_usock — is GONE with usock.sh: no client of the socket was left. Source: git history, src/usock_server/.
# DEVIATIONS §G "usock server removed".)

# TASKS #589 (W761 §12.4): `onu`, OUR musl replacement for the vendor `onu` CLI front end — the symlink
# /usr/sbin/onu -> omng (package OMNG_SBIN_APPLETS); the 20 boot calls + rpcd/falcon.sh/pon_watch reach it there.
# onu_sim.c is TEST ONLY (the fake /dev/onu0 behind the exec-diff harness) and is EXCLUDED from the applet; the standalone
# test binaries are built by src/onu_cli/tool.mk. onu_sce.c carries the SCE table/wrapper dumps (src/onu_cli/tool.mk links it).
OMNG_APPLETS              += onu

# TASKS #589 (W761 §12.5): `otop`/`gtop`, OUR musl replacements for the vendor optic/ONU "top" tools. Two thin front
# ends (src/{otop,gtop}/<tool>.c = group table + constants) over ONE shared batch engine (src/top/top_core.c, in
# OMNG_SHARED above). This ports the PROC groups (every gtop script caller) + the formatted (ioctl + float)
# groups + -h/-v/argv + the interactive tty UI — all of it (#589 complete). <tool>_sim.c is TEST ONLY (the fake
# /dev/{onu,optic}0 behind the exec-diff harness) and is EXCLUDED from the applet; the standalone test binaries are
# built by src/{otop,gtop}/tool.mk. The vendor ELFs ARE dropped and the symlinks installed.
OMNG_APPLETS              += otop gtop
OMNG_INC                  += -Isrc/otop
# gtop_fmt.c #includes otop/otop_common.h and calls the extern otop_* helpers (s16v/fxp/emit); otop_common.c is
# OMNG_SEALED_TO_SHARED (one copy with otop's since W867; the standalone tests: src/gtop/tool.mk GTOP_GRP_OBJS).

# TASKS #589 (W761 §12.6, W792): `optic`, OUR musl replacement for the vendor optic CLI + calibration engine — the
# symlink /usr/sbin/optic -> omng (package OMNG_SBIN_APPLETS). optic_cal.c computes in C double +
# libm (the omng link appends -lm). Its engine (optic_cal.c + config_apply's KEY MODEL from src/goi_decode + config_onu's
# archive parser) is OMNG_GOI_ENGINE, shared with ocal; omng_status.c is OMNG_SHARED. optic_sim.c is TEST ONLY (EXCLUDED);
# the standalone test binaries are built by src/optic/tool.mk.
OMNG_APPLETS              += optic
OMNG_INC                  += -Isrc/optic

# TASKS #589 (W790): `omci_simulate`, OUR musl replacement for the vendor daemon-log OMCI replayer — the symlink
# /usr/sbin/omci_simulate -> omng (package OMNG_SBIN_APPLETS). pipe_client.c is OMNG_SHARED (not duplicated here).
# The standalone test binaries are built by src/omci_simulate/tool.mk.
OMNG_APPLETS              += omci_simulate

# TASKS #589 (W761 §4, W790 §2): `gexdump`, OUR musl GPE exception-dump tool — the symlink
# /usr/sbin/gexdump -> omng (package OMNG_SBIN_APPLETS). Compiled WITHOUT GX_TEST_SEAMS (the real AF_PACKET/clock
# seams; gexdump_sim.c is TEST ONLY and EXCLUDED). The standalone test binaries are built by src/gexdump/tool.mk.
OMNG_APPLETS              += gexdump

# TASKS #589 step 7 (W793): `ocal`, OUR lib_cli-free optic-calibration server — the symlink /usr/sbin/ocal -> omng
# (package OMNG_SBIN_APPLETS). the %f verbs compute in C double (+ libm: -lm); ocal_server.c runs the server
# thread (-lpthread). ocal_sim.c is TEST ONLY (EXCLUDED); the standalone test binaries are built by src/ocal/tool.mk.
# W845: ocal_optic_drv_init runs the goi engine `optic config_apply` runs (OMNG_GOI_ENGINE, shared with optic).
OMNG_APPLETS              += ocal
OMNG_INC                  += -Isrc/ocal

# TASKS #663 (W938): `omci_ngd`, the status daemon beside omcid and the supervisor of the EEPROM monitor and ocal's server
# (src/omci_ngd/tool.mk: OMNG_SRC_omci_ngd / OMNG_FL_omci_ngd) — the symlink /usr/sbin/omci_ngd -> omng, started by procd
# (/etc/init.d/omci_ngd). Its libubus side (ngd_ubus.c) links OMNG_UB_LIBS below; the sfp_i2c files its monitor shares with the
# sfp_i2c applet are OMNG_SHARED (SFP_OMNG_SHARED), the goi engine ocal's server shares with optic is OMNG_GOI_ENGINE
OMNG_APPLETS              += omci_ngd

# W892 (TASKS #657 C4, W885 §7.3): `omng ngd_guard`, omci_ngd's stall guardian — exec'd by omci_ngd (posix_spawn, the event
# handles and the heartbeat page inherited) instead of a fork of the dynamic daemon. No symlink: omci_ngd runs
# `/usr/sbin/omng ngd_guard …`. ngd_drv.c (the real devices) is OMNG_SHARED (ngd_guard_age is ngd.h's inline since W907); the sandbox
# build of the same file is build/mips/ngd_guard.sbx (src/omci_ngd/tool.mk)
OMNG_APPLETS              += ngd_guard

# TASKS #669 (W947): `omng agent`, the agent API — the read verbs, the guide, the revert timer and the boot step in C; the write
# verbs exec the ucode program /usr/share/omci-ng/agent/agent.uc (src/agent/tool.mk). trace_dec.c (the recording's decoder) and
# omng_unitsnap.c (the flash fingerprint) are OMNG_SHARED
OMNG_APPLETS              += agent
OMNG_INC                  += -Isrc/agent

# TASKS #734 (W1189 §1.7 / §1.8, W1199): `omng profile`, the owner's ONT profile out of one module and into another — export
# (omcid's ubus profile_export + the credential scan), import (--plan / --install-only / the trial through agent.uc), list,
# remove (src/profile/tool.mk: OMNG_SRC_profile). No symlink: rpcd luci.gpon and agent.uc run `/usr/sbin/omng profile …`.
# gpon_keys.c, omng_prof_rows.c (the row grammar), omng_status.c and omng_ubus.c are OMNG_SHARED
OMNG_APPLETS              += profile
OMNG_INC                  += -Isrc/profile

# TASKS #789 (W1337): `omng lldp_mndp run|once`, the module's LLDP and MNDP announcements on its host link, transmit only
# (src/lldp_mndp/tool.mk). No symlink: its service /etc/init.d/lldp_mndp runs `/usr/sbin/omng lldp_mndp run` while
# gpon.onu.lldp_mndp is 1
OMNG_APPLETS              += lldp_mndp
OMNG_INC                  += -Isrc/lldp_mndp

# every applet has its list (W917: a list its tool.mk lost, or one read after this file, would link an EMPTY applet)
$(foreach a,$(OMNG_APPLETS),$(if $(strip $(OMNG_SRC_$(a))),,$(error src/omng/tool.mk: applet '$(a)' has no OMNG_SRC_$(a) - define it in its own tool.mk)))

OMNG_SH_OBJS := $(patsubst %.c,$(BM)/omngobj/sh/%.o,$(notdir $(OMNG_SHARED)))
OMNG_AP_OBJS := $(foreach a,$(OMNG_APPLETS),$(BM)/omngobj/ap/$(a).o)

TOOL_BINS  += $(BM)/omng $(addprefix $(BM)/,$(OMNG_APPLETS)) $(foreach a,$(OMNG_APPLETS),$(BM)/$(a).full)
TOOL_TESTS += test-omng

$(BM)/omngobj/sh $(BM)/omngobj/ap $(BL)/omngobj/sh:
	mkdir -p $@

# THE COMMANDS, ONE DEFINITION EACH (TASKS #834 part BLA): the rules below run them and $(BM)/omng.plan writes them for the
# mutation rows (tools/mutlib.py Plan: a mutant = this build with one file changed, its steps re-run in a shadow of the tree).
# W1438 (TASKS #856): OMNG_CC_SH and OMNG_CC_MAIN run for the plain objects in $(BM) and, with LTO_FL (the top Makefile's
# switch) as their last argument, for the release link's own in $(BL). W1441 part FL (TASKS #867): OMNG_CC_AP does too, and the
# release link (LTO) optimises EVERY object of omng as ONE unit — main.o, the shared modules, each applet's own files, lib/ and
# libubus / libubox (W1441_parts/FL.md (a): −35.9 KB of program, −12 KiB of EROFS; W1438 had measured only 196 B of xz for
# optimising each applet's objects among themselves). The release link reads the applets' LTO objects UNSEALED (GIMPLE passes
# through a partial link, so the seal cannot be kept there): two applets can no longer share a global name, and OMNG_UNSEAL_CHK
# below refuses the link when an applet defines a global that another applet, a shared module, lib/ or a C library archive
# defines (the archive case would otherwise be SILENT: a member nobody else pulls in loses its definition to the applet's).
# The PLAIN build keeps the seal (ld -r, every global but the applet's main made LOCAL by objcopy): every test, sandbox twin,
# mutant and build-plan step links the sealed applet objects exactly as before
OMNG_CC_SH   = $(CC) $(STATICFL) $(3) $(OMNG_INC) $(OMNG_SH_FL_$(basename $(notdir $(1)))) -c $(1) -o $(2)
OMNG_CC_AP   = $(CC) $(STATICFL) $(OMNG_INC) $(OMNG_FL_$(1)) -Dmain=omng_$(1)_main -include $(OMNG_DIR)/applet.h -c $(2) -o $(3)$(if $(4), $(4))
OMNG_LD_AP   = $(CROSS)ld -r -o $(BM)/omngobj/ap/$(1).rel $(BM)/omngobj/ap/$(1).d/*.o
OMNG_OC_AP   = $(CROSS)objcopy --keep-global-symbol=omng_$(1)_main $(BM)/omngobj/ap/$(1).rel $(BM)/omngobj/ap/$(1).o
OMNG_CC_MAIN = $(CC) $(STATICFL) $(3) '-DOMNG_NAME="omng"' '-DOMNG_APPLETS=$(foreach a,$(OMNG_APPLETS),X($(a)))' -c $(1) -o $(2)

# ($(1) a source, $(2) the object directory, $(3) the extra flags)
define OMNG_SHARED_RULE
$(2)/omngobj/sh/$(basename $(notdir $(1))).o: $(1) | $(2)/omngobj/sh
	$$(call OMNG_CC_SH,$$<,$$@,$(3))
endef
$(foreach s,$(OMNG_SHARED),$(eval $(call OMNG_SHARED_RULE,$(s),$(BM))))
$(foreach s,$(OMNG_SHARED),$(eval $(call OMNG_SHARED_RULE,$(s),$(BL),$(LTO_FL))))

# one applet: compile its files with main renamed, link them into one relocatable, keep only omng_<applet>_main global.
# The tool.mk that holds the applet's SOURCE LIST is a prerequisite (W867): a list that shrinks changes no file's date — a
# sealed copy moved into OMNG_SHARED stayed in the old relocatable, which the link then preferred, silently. Since W917 the
# list is in the applet's own directory: the tool.mk beside its first file (and this one, for the flags and OMNG_INC). Each
# file's compile writes its own dependency file naming the applet's object (tools/depcc.sh --target); the old ones go first,
# so a file that left the list leaves no rule behind.
define OMNG_APPLET_RULE
$(BM)/omngobj/ap/$(1).o: $$(OMNG_SRC_$(1)) $(OMNG_DIR)/tool.mk \
		$$(wildcard $$(dir $$(firstword $$(OMNG_SRC_$(1))))tool.mk) | $(BM)/omngobj/ap
	rm -rf $(BM)/omngobj/ap/$(1).d && mkdir -p $(BM)/omngobj/ap/$(1).d && rm -f $(BM)/omngobj,ap,$(1).d,*.o.d
	set -e; for f in $$(OMNG_SRC_$(1)); do \
	  $$(call OMNG_CC_AP,$(1),$$$$f,$(BM)/omngobj/ap/$(1).d/$$$$(basename $$$$f .c).o); done
	$$(call OMNG_LD_AP,$(1))
	$$(call OMNG_OC_AP,$(1))
endef
$(foreach a,$(OMNG_APPLETS),$(eval $(call OMNG_APPLET_RULE,$(a))))

# W1441 part FL: the release link's applet objects — each applet file compiled as its plain object is, + LTO_FL (slim), one object
# per file under $(BL)/omngobj/ap/<applet>.d/, never sealed (above). A file that leaves its list leaves its object unread
OMNG_AP_LOBJ  = $(BL)/omngobj/ap/$(1).d/$(basename $(notdir $(2))).o
OMNG_AP_LOBJS = $(foreach a,$(OMNG_APPLETS),$(foreach f,$(OMNG_SRC_$(a)),$(call OMNG_AP_LOBJ,$(a),$(f))))
define OMNG_APPLET_LTO_RULE
$(call OMNG_AP_LOBJ,$(1),$(2)): $(2) $(OMNG_DIR)/tool.mk $$(wildcard $$(dir $$(firstword $$(OMNG_SRC_$(1))))tool.mk)
	@mkdir -p $$(@D)
	$$(call OMNG_CC_AP,$(1),$(2),$$@,$(LTO_FL))
endef
$(foreach a,$(OMNG_APPLETS),$(foreach f,$(OMNG_SRC_$(a)),$(eval $(call OMNG_APPLET_LTO_RULE,$(a),$(f)))))
# THE GUARD the seal was (W1441 part FL): every global an applet's release objects define (its main excepted) against every other
# applet's, and against every global of what the link also reads — main.o, the shared modules, libng.a, libubus / libubox, the C
# library and libgcc (read by gcc-nm: an LTO object's symbols are in its GIMPLE) — src/omng/unseal_check.py; a name defined
# twice stops the build, naming both
OMNG_UNSEAL_CHK = python3 $(OMNG_DIR)/unseal_check.py --nm $(CROSS)gcc-nm \
	$(foreach a,$(OMNG_APPLETS),--applet '$(a)=$(foreach f,$(OMNG_SRC_$(a)),$(call OMNG_AP_LOBJ,$(a),$(f)))') \
	--other '$(BL)/omngobj/main.o $(patsubst $(BM)/%,$(BL)/%,$(OMNG_SH_OBJS) $(BM)/libng.a) $(OMNG_UB_LIBS) \
	         $(shell $(MIPSCC) $(STATICFL) -print-file-name=libc.a) $(shell $(MIPSCC) $(STATICFL) -print-libgcc-file-name)'

# tool.mk is a prerequisite: the applet list is compiled INTO main.o (-DOMNG_APPLETS), so a new applet must rebuild it
# (2026-09-30: without it, adding qos_hw left the old dispatcher in place — `omng qos_hw` answered "usage", rc 127)
$(BM)/omngobj/main.o: $(OMNG_DIR)/omng.c $(OMNG_DIR)/tool.mk | $(BM)/omngobj/ap
	$(call OMNG_CC_MAIN,$<,$@)
$(BL)/omngobj/main.o: $(OMNG_DIR)/omng.c $(OMNG_DIR)/tool.mk | $(BL)/omngobj/sh
	$(call OMNG_CC_MAIN,$<,$@,$(LTO_FL))

# -lm (float is allowed in omng since TASKS #606, 2026-10-21: optic_cal.c, gd_core.c, ocal, sfp_i2c's DDM / dBm, otop use
# libm / libgcc's soft-float; omcid, its own program, stays float-free) and -lpthread (ocal_server.c) go AFTER libng.a, before libc — the src/optic + src/ocal tool.mk link pattern. $^ ends with
# libng.a, so append the two libraries here.
# OMNG_UB_LIBS (TASKS #663, W938): OpenWrt's libubus / libubox ARCHIVES from the target staging dir (the ubus package builds
# libubus.a beside the shared library: package/system/ubus/patches/100-libubus-static.patch) — omci_ngd's ubus side, linked
# statically: no NEEDED, no loader, omng's start cost (W828 Decision 4). Both archives are OpenWrt's slim-LTO objects
# (PKG_BUILD_FLAGS lto): the link runs their LTO through the linker plugin. The image keeps the shared libraries for procd, rpcd,
# ubusd and omcid.
OMNG_UB_LIBS = $(TARGET_STAGING)/usr/lib/libubus.a $(TARGET_STAGING)/usr/lib/libubox.a
# OMNG_LINK_IN(DIR): what the link reads — main.o, the applets, the shared modules and libng.a from an object directory: $(BM)
# (plain, the applets sealed) or $(BL) (LTO: the release link, top Makefile REL — the applets' own files unsealed, W1441 part
# FL); OMNG_LINK(OUT,DIR,EXTRA): the link, EXTRA = LTO_LD (W1438)
OMNG_LINK_IN = $(patsubst $(BM)/%,$(1)/%,$(BM)/omngobj/main.o) $(if $(filter $(BL),$(1)),$(OMNG_AP_LOBJS),$(OMNG_AP_OBJS)) \
               $(patsubst $(BM)/%,$(1)/%,$(OMNG_SH_OBJS) $(BM)/libng.a)
OMNG_LINK    = $(CC) $(STATICFL) $(LDSTATIC) $(3) -o $(1) $(call OMNG_LINK_IN,$(2)) $(OMNG_UB_LIBS) -lpthread -lm
OMNG_STRIP   = $(STRIP) -o $(1) $(2)
$(BM)/omng.full: $(call OMNG_LINK_IN,$(REL)) $(if $(TARGET_STAGING),$(OMNG_UB_LIBS))
	$(OMCID_GLUE_CHK)
	$(if $(LTO_ON),$(OMNG_UNSEAL_CHK))
	$(call OMNG_LINK,$@,$(REL),$(LTO_LD))
# the sandbox build of the daemon links the same archives (src/omci_ngd/tool.mk; TARGET_STAGING is known only from here on)
$(BM)/omci_ngd.sbx: $(if $(TARGET_STAGING),$(OMNG_UB_LIBS))
$(BM)/omng: $(BM)/omng.full
	$(call OMNG_STRIP,$@,$<)

# THE BUILD PLAN (TASKS #834 part BLA): omng's build step by step, each step the command its rule above runs (the same
# definitions), for the mutation rows — tools/mutlib.py Plan rebuilds a mutant from it (the tree plus one changed file: the
# steps that file reaches, re-run in a shadow of the tree over this build's own objects), so a mutation row neither copies the
# tree nor runs make. Records (TAB-separated): P the program · E an exported variable · H the headers (every file the plan's
# compiles read besides their sources, from the compiler's own dependency files; a mutated one re-runs every @H step, as make
# rebuilds the objects whose compile read it) · S out, inputs, command (without the dependency writer: a mutant's build
# writes no dependency file, and the plan names no path of the tree), in build order. Written by the SHELL, one record a
# recipe line (a traced process: make's own $(file) writes are invisible to the suites' input recorder, which would read the
# plan as "changed while the suite ran"; one line per record keeps every argument far below the kernel's 128 KiB), into a
# temporary renamed over the plan — so `make -n` prints the plan's whole text and writes nothing.
# W1438 (TASKS #856): the plan is omng's PLAIN build (its objects in $(BM), the ordinary link: LTO=0's), never the LTO link the
# tree's omng.full gets — a mutant pays one object and an ordinary link, not the whole program's optimisation; so the plan
# depends on the plain objects (their dependency files make its H record) as well as on omng.full (the program the rows run).
define OMNG_NL


endef
OMNG_T := $(subst x,	,x)
OMNG_PLAN_REC = printf '%s\n' '$(subst ','\'',$(call NO_DEPCC,$(1)))' >> $@.tmp$(OMNG_NL)
OMNG_AP_DOBJ = $(BM)/omngobj/ap/$(1).d/$(basename $(notdir $(2))).o
OMNG_PLAN_AP = $(foreach f,$(OMNG_SRC_$(1)),$(call OMNG_PLAN_REC,S$(OMNG_T)$(call OMNG_AP_DOBJ,$(1),$(f))$(OMNG_T)$(f) @H$(OMNG_T)$(call OMNG_CC_AP,$(1),$(f),$(call OMNG_AP_DOBJ,$(1),$(f)))))$(call OMNG_PLAN_REC,S$(OMNG_T)$(BM)/omngobj/ap/$(1).rel$(OMNG_T)$(foreach f,$(OMNG_SRC_$(1)),$(call OMNG_AP_DOBJ,$(1),$(f)))$(OMNG_T)$(call OMNG_LD_AP,$(1)))$(call OMNG_PLAN_REC,S$(OMNG_T)$(BM)/omngobj/ap/$(1).o$(OMNG_T)$(BM)/omngobj/ap/$(1).rel$(OMNG_T)$(call OMNG_OC_AP,$(1)))
OMNG_LIB_SRC = $(patsubst $(BM)/obj/lib/%.o,lib/%.c,$(1))
OMNG_SH_OBJ  = $(BM)/omngobj/sh/$(basename $(notdir $(1))).o
# the plan's compiles (their outputs) and their sources: H is what the first read beyond the second
OMNG_PLAN_CC_OUT = $(LIB_OBJS) $(OMNG_SH_OBJS) $(foreach a,$(OMNG_APPLETS),$(foreach f,$(OMNG_SRC_$(a)),$(call OMNG_AP_DOBJ,$(a),$(f)))) \
                   $(BM)/omngobj/main.o
OMNG_PLAN_CC_SRC = $(PURE_SRC) $(SYS_SRC) $(OMNG_SHARED) $(foreach a,$(OMNG_APPLETS),$(OMNG_SRC_$(a))) $(OMNG_DIR)/omng.c
TOOL_BINS += $(BM)/omng.plan
$(BM)/omng.plan: $(call OMNG_LINK_IN,$(BM)) $(BM)/omng.full
	rm -f $@.tmp
	$(call OMNG_PLAN_REC,# $@ — omng's build plan: written by make (src/omng/tool.mk) and read by tools/mutlib.py Plan)
	$(call OMNG_PLAN_REC,P$(OMNG_T)$(BM)/omng)
	$(call OMNG_PLAN_REC,E$(OMNG_T)STAGING_DIR$(OMNG_T)$(STAGING_DIR))
	@for d in $(foreach o,$(OMNG_PLAN_CC_OUT),$(call BM_DEPFILE,$(o))); do test -s "$$d" || \
	  { echo "$@: no dependency file $$d (its compile did not run through tools/depcc.sh)" >&2; exit 1; }; done
	$(call OMNG_PLAN_REC,H$(OMNG_T)$(call BM_DEPS_READ,$(OMNG_PLAN_CC_OUT),$(OMNG_PLAN_CC_SRC)))
	$(foreach o,$(LIB_OBJS),$(call OMNG_PLAN_REC,S$(OMNG_T)$(o)$(OMNG_T)$(call OMNG_LIB_SRC,$(o)) @H$(OMNG_T)$(call LIB_CC,$(call OMNG_LIB_SRC,$(o)),$(o))))
	$(call OMNG_PLAN_REC,S$(OMNG_T)$(BM)/libng.a$(OMNG_T)$(LIB_OBJS)$(OMNG_T)$(call LIBNG_AR,$(BM)/libng.a,$(LIB_OBJS)))
	$(foreach s,$(OMNG_SHARED),$(call OMNG_PLAN_REC,S$(OMNG_T)$(call OMNG_SH_OBJ,$(s))$(OMNG_T)$(s) @H$(OMNG_T)$(call OMNG_CC_SH,$(s),$(call OMNG_SH_OBJ,$(s)))))
	$(foreach a,$(OMNG_APPLETS),$(call OMNG_PLAN_AP,$(a)))
	$(call OMNG_PLAN_REC,S$(OMNG_T)$(BM)/omngobj/main.o$(OMNG_T)$(OMNG_DIR)/omng.c @H$(OMNG_T)$(call OMNG_CC_MAIN,$(OMNG_DIR)/omng.c,$(BM)/omngobj/main.o))
	$(call OMNG_PLAN_REC,S$(OMNG_T)$(BM)/omng.full$(OMNG_T)$(call OMNG_LINK_IN,$(BM))$(OMNG_T)$(call OMNG_LINK,$(BM)/omng.full,$(BM)))
	$(call OMNG_PLAN_REC,S$(OMNG_T)$(BM)/omng$(OMNG_T)$(BM)/omng.full$(OMNG_T)$(call OMNG_STRIP,$(BM)/omng,$(BM)/omng.full))
	mv -f $@.tmp $@

$(addprefix $(BM)/,$(OMNG_APPLETS)): $(BM)/omng
	ln -sfn omng $@
$(foreach a,$(OMNG_APPLETS),$(BM)/$(a).full): $(BM)/omng.full
	ln -sfn omng.full $@

.PHONY: test-omng
# (W867: + sealed_check.py — no source file in two applets' lists or in a list and OMNG_SHARED: a sealed copy is the same bytes
#  linked twice)
test-omng: $(BM)/omng $(addprefix $(BM)/,$(OMNG_APPLETS))
	python3 $(OMNG_DIR)/test/sealed_check.py --selftest > /dev/null || python3 $(OMNG_DIR)/test/sealed_check.py --selftest
	@python3 $(OMNG_DIR)/test/sealed_check.py --shared '$(OMNG_SHARED)' $(foreach a,$(OMNG_APPLETS),--applet '$(a)=$(OMNG_SRC_$(a))')
	python3 $(OMNG_DIR)/test/omng_test.py --bin $(abspath $(BM)) --readelf $(READELF) --nm $(CROSS)nm \
	        --applets '$(OMNG_APPLETS)' --qemu $(QEMU)

# W855: every applet keeps ONE command-line convention — --help / -h on stdout with rc 0, an unknown option (and, for the
# verb tools, an unknown verb) rc 2 naming it on stderr, a bare call that returns and says why when it fails, no internal
# jargon in any output — each run under qemu in a bubblewrap sandbox (tools/cli_convention.py; its LEDGER holds the
# deliberate exceptions with their reasons, a stale row fails). --selftest first: the judge on known answers.
TOOL_TESTS += test-cli-convention
.PHONY: test-cli-convention
test-cli-convention: $(BM)/omng $(addprefix $(BM)/,$(OMNG_APPLETS))
	python3 tools/cli_convention.py --bin $(abspath $(BM)) --qemu $(QEMU) --selftest

# TASKS #673 + W1038 (R4 #7): a child is started spawn-style (lib/proc), and the forks left are each known (tools/no_fork_check.py).
# ELF axis — no fork-family function LINKED into a threaded or resident program: omcid, omci_ngd (its modules included),
# ngd_guard, the agent (`omng agent idle|timer`). An applet's ELF is <applet>.reach: its object linked ALONE with every shared
# object and library exactly as omng.full links them (--gc-sections keeps only what the applet reaches). TEST LINKS ONLY, never
# shipped. Census axis — every fork CALL in our C sources (+ pon_watch.c outside PW_SELFTEST) is a LEDGER row with its reason
# (the monitor's reboot is the one resident fork left: its last act). --selftest first: the ELF check on three known programs
# and the census reader on known texts.
NOFORK_REACH := omci_ngd ngd_guard agent
$(BM)/omngobj/reach_main_%.o: src/omci_ngd/test/reach_main.c | $(BM)/omngobj/ap
	$(CC) $(STATICFL) -DREACH_MAIN=omng_$*_main -c -o $@ $<
$(addprefix $(BM)/,$(addsuffix .reach,$(NOFORK_REACH))): $(BM)/%.reach: $(BM)/omngobj/reach_main_%.o $(BM)/omngobj/ap/%.o \
		$(OMNG_SH_OBJS) $(BM)/libng.a $(if $(TARGET_STAGING),$(OMNG_UB_LIBS))
	$(OMCID_GLUE_CHK)
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ $(filter-out $(OMNG_UB_LIBS),$^) $(OMNG_UB_LIBS) -lpthread -lm
TOOL_TESTS += test-no-fork
.PHONY: test-no-fork
test-no-fork: $(addprefix $(BM)/,$(addsuffix .reach,$(NOFORK_REACH))) $(BM)/omcid
	python3 tools/no_fork_check.py --selftest --cc $(CC) --readelf $(READELF)
	for a in $(NOFORK_REACH); do python3 tools/no_fork_check.py --readelf $(READELF) --anchor omng_$${a}_main $(BM)/$$a.reach || exit $$?; done
	python3 tools/no_fork_check.py --readelf $(READELF) --anchor main $(BM)/omcid
	python3 tools/no_fork_check.py --census $(BIG) --src $(PON_WATCH_C)
