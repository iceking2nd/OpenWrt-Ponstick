#
# GPON Optic (FALC ON laser/optics) driver — ported from Lantiq 4.5.0 source.
# Modeled on package/kernel/lantiq/ltq-tapi.
#
# THE SOURCE IS src/ (W1436, TASKS #808): the whole driver tree — the public 4.5.0 tarball with our port applied —
# committed here and copied into build_dir by Build/Prepare/Default. A change to the driver is an edit there; git is its
# history. Until W1436 the package downloaded the tarball and applied a series of 414 patches (the names DEVIATIONS.md and
# the code comments still cite are those patches', as labels).
#
include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=gpon_optic_drv
# PKG_VERSION names build_dir's gpon_optic_drv-4.5.0 directory, the path every tool reads: keep it.
PKG_VERSION:=4.5.0
PKG_RELEASE:=9
PP_DRIVER_REV:=r708

PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=BSD-2-Clause-Patent GPL-2.0

PKG_FIXUP:=autoreconf
PKG_EXTMOD_SUBDIRS:=src
PKG_CHECK_FORMAT_SECURITY:=0

include $(INCLUDE_DIR)/package.mk
# (W1455 KT) the .ko is built against the gate-only kernel tree: the shipped falcon kernel has no loadable-module support
include $(TOPDIR)/package/gpon/ko-gate.mk

define Build/Prepare
	$(call Build/Prepare/Default)
	printf '#define PP_DRIVER_REV "%s"\n' '$(PP_DRIVER_REV)' > $(PKG_BUILD_DIR)/src/include/pp_driver_rev.h
endef

define KernelPackage/gpon-optic-drv
  SUBMENU:=Network Devices
  TITLE:=Lantiq FALC ON GPON optic (laser) driver
  DEPENDS:=@TARGET_lantiq_falcon +kmod-ltq-ifxos
  # BUILT IN, NOT INSTALLED (the owner, 2026-12-06, TASKS #876; W1455 BI2): mod_optic is linked into the kernel from THIS
  # package's src/ (kernel patch 931, target/linux/lantiq/gpon-builtin.sh; its globals gtc / status / sys1 renamed there, the
  # .ko keeps them). The package still builds src/mod_optic.ko — the object every oracle gate reads (build_verify.sh's
  # FRESHOPTIC) — but installs nothing: no FILES, no AUTOLOAD (the modules.d slot was 30: after ifxos and sfp_i2c, before
  # onu; drivers/gpon/Makefile links it there).
endef

define KernelPackage/gpon-optic-drv/description
  FALC ON GPON optical interface (laser/optics) driver for the Lantiq Falcon
  (PEB/PEF 98035) SFP ONT, ported from the public 4.5.0 source to kernel 6.12.
endef

MAKE_FLAGS += \
	$(KERNEL_MAKE_FLAGS) \
# ⭐ THE BLANKET -Wno-error IS GONE (2026-09-04), AND UNLIKE gpon-onu-drv THIS PACKAGE NEEDS NO
# REPLACEMENT AT ALL: mod_optic compiles with ZERO warnings under GCC 15, so -Werror
# (CONFIG_KERNEL_WERROR=y) is simply satisfied. There is nothing to suppress and no threshold to set.
#
# How it got there, from a census of 22 warnings all in one class (-Wmissing-prototypes):
#   999zzzzzzzzzzb3  STATIC expanded to NOTHING inside #ifdef INCLUDE_DEBUG_SUPPORT, making all 71
#                    STATIC-marked definitions GLOBAL.  22 -> 11, and the binding moved toward the
#                    oracle (FUNC GLOBAL/LOCAL: oracle 0/549, ours 607/180 -> 575/203).
#   999zzzzzzzzzzb4  the last 11 -- all single-TU once comment-only references were discounted --
#                    became static, except optic_probe which keeps a PROTOTYPE and stays GLOBAL
#                    because reg_effect.py's register-base discovery keys on that literal symbol.
#                    11 -> 0.
# ⚠ Two MISSING CALL SITES surfaced on the way, both invisible until the binding was fixed (a GLOBAL
#   symbol is always "used" as far as the compiler knows): optic_strtoul here, and
#   sce_dbg_session_stop in mod_onu. Both are marked __maybe_unused, NOT deleted.
# ⛔ If a warning ever reappears here, FIX IT. Do not re-add a blanket -Wno-error: that is what let
#   290 warnings accumulate across the two packages unseen, including a malformed #include that had
#   been in the tree since patch 310/440.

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
MAKE_FLAGS += CFLAGS_MODULE="-O2 -mno-dsp -include gpon_gpio.h"

CONFIGURE_ARGS += \
	ARCH=$(LINUX_KARCH) \
	--enable-linux-26 \
	--enable-kernelbuild="$(LINUX_DIR)" \
	--enable-kernelincl="$(LINUX_DIR)/include" \
	--enable-ifxos-include="-I$(STAGING_DIR)/usr/include/ifxos" \
	--enable-ifxos-library="$(STAGING_DIR)/usr/lib" \
	--enable-procfs

$(eval $(call KernelPackage,gpon-optic-drv))
