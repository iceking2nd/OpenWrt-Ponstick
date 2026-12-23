#
# GPON SFP EEPROM emulation (mod_sfp_i2c) — the FIFTH stock module, and the only one with no
# upstream source at all. Written from the 7.5.1 binary oracle; see
#   port_scoping/SFP_I2C_PORT_BRIEFING_2026-08-19.md      (adjudications, traps, deviations)
#   port_scoping/SFP_I2C_DISPATCH_ORACLE_SPEC_2026-08-17.md
#   port_scoping/a4_specs/W1{0,1,2,3}_SFP_I2C_*.md
#
# ⚠ UNLIKE ITS SIBLINGS, THIS PACKAGE CARRIES ITS OWN SOURCE. gpon-onu-drv and gpon-optic-drv fetch
#   the public 4.5.0 tarball and patch it; there is no 4.5.0 sfp_i2c, so `src/` here IS the source and
#   Build/Prepare copies it into the build dir. Consequences worth knowing: there is no `patches/`
#   directory, `PKG_FIXUP:=autoreconf` and the `CONFIGURE_ARGS` block do not apply, and editing the
#   code means editing this package rather than adding a 9xx patch.
#
# ⭐ THE EEPROM ENGINE IS THIS PACKAGE'S OWN (W706) AND THE ONLY ONE (W915, TASKS #658 D3, user 2026-10-25: "We only ship
#   one thing"): sfp_i2c_tc.bin, built from src/engine/ (by Build/Compile here; for the kernel, which carries it built in, by
#   target/linux/lantiq/gpon-builtin.sh), requested by its bare name.
#   7.5.1's vendor sfp_i2c_vpe.bin (on VPE1) is not shipped and mod_sfp_i2c has no path that could load it
#   (#FAITHFUL-DEVIATION(sfp_i2c one engine), DEVIATIONS §G).
#   ⚠ THE PATH IS THE BARE NAME, as 7.5.1's was — measured, not assumed: `strings -a` of the oracle mod_sfp_i2c.ko yields exactly
#   one .bin string, "sfp_i2c_vpe.bin", and no "a2x" string at all (the a2x/ prefix is mod_onu's 4.5.0 behaviour and does NOT
#   generalise to the set). Filing the engine under a prefix would make it run nothing, SILENTLY at the host's side: the driver
#   logs "Error loading engine" and the host reads no EEPROM.
#
include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=gpon_sfp_i2c_drv
PKG_VERSION:=2.2.1
PKG_RELEASE:=7
PP_DRIVER_REV:=r705

PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=GPL-2.0

PKG_CHECK_FORMAT_SECURITY:=0

include $(INCLUDE_DIR)/package.mk
# (W1455 KT) the .ko is built against the gate-only kernel tree: the shipped falcon kernel has no loadable-module support
include $(TOPDIR)/package/gpon/ko-gate.mk

define KernelPackage/gpon-sfp-i2c-drv
  SUBMENU:=Network Devices
  TITLE:=Lantiq FALC ON SFP EEPROM emulation (I2C slave)
  DEPENDS:=@TARGET_lantiq_falcon
  # BUILT IN, NOT INSTALLED (the owner, 2026-12-06, TASKS #876; W1455 BI2): mod_sfp_i2c is linked into the kernel from THIS
  # package's src/ and its engine sfp_i2c_tc.bin is built into the kernel too (CONFIG_EXTRA_FIRMWARE: the init requests it
  # before the root is mounted) — kernel patch 931, target/linux/lantiq/gpon-builtin.sh, which runs engine/build_engine.sh
  # itself. The package still builds mod_sfp_i2c.ko and sfp_i2c_tc.bin here — what the oracle gates and the engine checks
  # read (build_verify.sh's FRESHSFP) — but installs neither: no FILES, no AUTOLOAD, no /lib/firmware file.
  # ⭐ #FAITHFUL-DEVIATION(sfp_i2c tc engine) (W706, TASKS #535 blocker a): our EEPROM engine, built from src/engine/ and run
  # on thread context 2 — the module's only engine (#FAITHFUL-DEVIATION(sfp_i2c one engine), W915): if it cannot start, the
  # EEPROM is not emulated and the module says so (KERN_ERR); there is no second engine to fall back to.
  # NO PARAMETER at load, as when AutoLoad wrote a bare `mod_sfp_i2c` where the vendor images write `mod_sfp_i2c debug=3`:
  # unobservable — our default is 4 (the oracle's one-byte `.data.sfp_i2c_debug` = 0x04) and `sfp_i2c_debug` is READ
  # NOWHERE in the module (0 relocation hits, section and bare-symbol form). No reload either: a built-in driver cannot be
  # unloaded, so reload_i2c.sh (stock's rmmod / insmod tool, which needed OUR gpio34 free in sfp_i2c_exit,
  # #FAITHFUL-FIX(sfp_i2c gpio34 free)) left the image with it (stock2_payload.py DROPPED_BIN).
  # ORDER: mod_sfp_i2c initialises FIRST of the GPON set after ifxos, BEFORE optic and onu (drivers/gpon/Makefile; the
  # modules.d slot was 20). MEASURED from three independent FULL vendor rootfs images whose etc/modules.d/ all agree
  # (unpacked/chinese_build_19.07/ma5671a_rootfs and both unpacked/zyxel/rootfs_{A,B}):
  #     10-ifxos -> 60-gpon-sfp-i2c-gpio-drv -> 70-gpon-optic-drv -> 80-gpon-onu-drv
  #                                             81-onu-drv-netdev     82-onu-drv-led-trigger
  # 🔴 init.d START values (optic.sh 60 / onu.sh 61 / sfp_eeprom.sh 62) are NOT module-load order: reading them that way put
  # this module at 40 until 2026-08-20. ⚠ EVIDENCE GRADE: packaging evidence, not oracle evidence (a .ko cannot know when it
  # is loaded; three shipping builds agreeing is the strongest obtainable), and the order is not link-critical: mod_sfp_i2c
  # imports zero optic_* / onu_* symbols and mod_onu zero vpe1_*. ⛔ Never settle it from
  # port_scoping/stock_bench_baseline/stock_dmesg_baseline.txt: that file is ALPHABETICALLY SORTED (TOOL_BLINDSPOTS.md).
endef

define KernelPackage/gpon-sfp-i2c-drv/description
  Emulates the SFF-8472 A0/A2 EEPROM pages that the host router reads over I2C to identify the
  module. The SoC emulates the EEPROM: there is no physical chip. The byte-level I2C state machine
  is our engine sfp_i2c_tc.bin on thread context 2; this driver owns the shared-memory region, the
  character devices (sfp_eeprom0/1) and the 14-verb ioctl surface that userland uses to program the pages.
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
	printf '#define PP_DRIVER_REV "%s"\n' '$(PP_DRIVER_REV)' > $(PKG_BUILD_DIR)/pp_driver_rev.h
endef

# ⭐ -O2 PINNED FOR THE GPON DRIVERS (2026-09-23). The kernel is built -Os (CONFIG_KERNEL_CC_OPTIMIZE_FOR_SIZE — it cuts
#   the kernel's RAM footprint), and kbuild appends CFLAGS_MODULE AFTER the kernel's own -O level
#   ⚠ If the kernel is ever built -O2 again: KERNEL_CFLAGS needs -fno-tree-vectorize and THIS line needs
#   -ftree-vectorize -fvect-cost-model=very-cheap as well (the recipe and why: BOOT_BASELINE_2026-09-27.md §8, #482).
#   (scripts/Makefile.lib: `c_flags = … $(_c_flags) $(modkern_cflags)`), so this one variable keeps the module at -O2,
#   the level every gate and byte comparison against the oracle was calibrated on (and -mno-dsp below keeps the emission
#   those gates were written against).
#   Verified by comparing each rebuilt module's .text with the previous image's (STATUS.md, r543).
# ⛔ -mno-dsp FOR NOW (r548). `-mdsp -ffixed-ac1hi -ffixed-ac1lo -ffixed-ac2hi -ffixed-ac2lo -ffixed-ac3hi -ffixed-ac3lo`
#   is SAFE for these drivers — measured by recompiling every mod_onu + mod_optic object with GCC 15.3: 221 DSP indexed
#   loads, 0 accumulator ($ac1-$ac3, which belong to user programs), 0 SIMD, 149,094 -> 148,960 instructions (-0.09 %);
#   modules load after trap_init() sets Status.MX. r547 built it and its bless FAILED on instruments, not code: gates 2hc
#   and 2dy match zero stores only as `sw/sh $zero` (GCC now stores a register holding 0), 6au imm_diff and 6u-c ret_set
#   do not recognise a switch table dispatched with `lwx`. Re-enable (the flag string above) only together with those
#   instruments taught the -mdsp forms — never by loosening a gate. Plain -mdsp puts 6 accumulator instructions into
#   mod_onu (psm_total_counter_get); port_scoping/scripts/kernel_dsp_check.py (gate 2ht) fails any module that has one.
# #FAITHFUL-DEVIATION(gpio base) (TASKS #550, 2026-10-09; DEVIATIONS F-GPIO-BASE): `-include gpon_gpio.h` (kernel patch 916)
#   puts the SoC-pin -> gpiolib-number translation in front of every object: each legacy integer GPIO call (gpio_request …
#   gpio_to_irq, gpio_to_desc) passes its SoC pin through falcon_gpio_num() at the call site, because the falcon banks now
#   register at dynamic bases. Everything a driver stores or reports keeps the SoC number 7.5.1 uses.
define Build/Compile
	+$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)" CFLAGS_MODULE="-O2 -mno-dsp -include gpon_gpio.h" modules
	# the engine: freestanding, linked at vpe1_load_addr (src/engine/build_engine.sh, src/engine/engine.ld)
	$(PKG_BUILD_DIR)/engine/build_engine.sh "$(TARGET_CC_NOCACHE)" "$(TARGET_CROSS)objcopy" $(PKG_BUILD_DIR)
endef

MAKE_FLAGS += \
	$(KERNEL_MAKE_FLAGS) \
	# 🔴 `-Werror`, NOT `-Wno-error`. THIS package is ~1000 lines we wrote ourselves from the binary
	# oracle, and it compiles with ZERO warnings (measured 2026-08-20, whole build, `V=s`), so
	# `-Wno-error` bought nothing here and would only have silenced the next one.
	# ✅ CORRECTED 2026-09-04 — THE ASYMMETRY THIS COMMENT DESCRIBED IS GONE, AND THE RULE BELOW WON.
	# It used to read: "the asymmetry with the two sibling packages is DELIBERATE. gpon-onu-drv and
	# gpon-optic-drv keep `-Wno-error` because they are patched 4.5.0 VENDOR trees that warn
	# copiously and are not ours to clean." That was true when written and is now false in both
	# halves. Both siblings dropped their blanket `-Wno-error` entirely: 290 warnings in 13 classes
	# went to **0 warnings, 0 errors** with `-Werror` live and ZERO KCFLAGS, and the last named-class
	# suppression (`-Wno-error=frame-larger-than=`, onu only) was deleted at r400 once every frame
	# was measured under 1024 B. ⇒ All three gpon packages now build warning-free with -Werror.
	# ⭐ The lesson is this file's own last line, which was right all along and simply had not been
	# applied to its siblings: fix the code, and fall back to a suppression only with a note saying
	# WHICH warning and WHY.
	# ⚠ THE TRADE-OFF, stated: a future kernel bump that introduces a new warning will now FAIL this
	# package's build rather than pass quietly. That is the intent — for a module this size, written
	# this recently, a new warning is worth a look. If a bump ever blocks on something genuinely
	# trivial, fix the code, and only fall back to -Wno-error with a note saying which warning and why.
	KCFLAGS="-Werror"

$(eval $(call KernelPackage,gpon-sfp-i2c-drv))
