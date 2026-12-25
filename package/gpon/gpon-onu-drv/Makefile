#
# GPON ONU (FALC ON MAC/GTC/GPE) driver — ported from Lantiq 4.5.0 source.
# Depends on kmod-gpon-optic-drv (mod_onu uses mod_optic) and kmod-ltq-ifxos.
#
# THE SOURCE IS src/ (W1436, TASKS #808): the whole driver tree — the public 4.5.0 tarball with our port applied —
# committed here and copied into build_dir by Build/Prepare/Default. A change to the driver is an edit there; git is its
# history. Until W1436 the package downloaded the tarball and applied a series of 558 patches (the names DEVIATIONS.md and
# the code comments still cite are those patches', as labels).
#
include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=gpon_onu_drv
# PKG_VERSION names build_dir's gpon_onu_drv-4.5.0 directory, the path every tool reads: keep it.
PKG_VERSION:=4.5.0
PKG_RELEASE:=108
PP_DRIVER_REV:=r708

PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=BSD-2-Clause-Patent GPL-2.0

PKG_FIXUP:=autoreconf
PKG_EXTMOD_SUBDIRS:=src netdev led-trigger
PKG_CHECK_FORMAT_SECURITY:=0

include $(INCLUDE_DIR)/package.mk
# (W1455 KT) the .ko is built against the gate-only kernel tree: the shipped falcon kernel has no loadable-module support
include $(TOPDIR)/package/gpon/ko-gate.mk

define Build/Prepare
	$(call Build/Prepare/Default)
	printf '#define PP_DRIVER_REV "%s"\n' '$(PP_DRIVER_REV)' > $(PKG_BUILD_DIR)/src/include/pp_driver_rev.h
endef

define KernelPackage/gpon-onu-drv
  SUBMENU:=Network Devices
  TITLE:=Lantiq FALC ON GPON ONU (MAC/GTC/GPE) driver
  # +gpon-stack-firmware (W911, TASKS #658 W904 F6): mod_onu's gpei loads lib/firmware/sfu/*.bin (the GPE + TSE images) — the
  # driver is the firmware's consumer, so the driver names it (until W911 the firmware package depended on the kmods instead)
  DEPENDS:=@TARGET_lantiq_falcon +kmod-ltq-ifxos +kmod-gpon-optic-drv +gpon-stack-firmware
  # BUILT IN, NOT INSTALLED (the owner, 2026-12-06, TASKS #876; W1455 BI2): mod_onu, mod_onu_led_trigger and mod_onu_netdev
  # are linked into the kernel from THIS package's src/ (kernel patch 931, target/linux/lantiq/gpon-builtin.sh). The package
  # still builds src/mod_onu.ko, led-trigger/mod_onu_led_trigger.ko and netdev/mod_onu_netdev.ko — the objects every oracle
  # gate reads (build_verify.sh's FRESHKO) — but installs none: no FILES, no AUTOLOAD (the modules.d entry
  # 35-gpon-onu-drv loaded them in the order mod_onu, mod_onu_led_trigger, mod_onu_netdev; drivers/gpon/onu/Kbuild links
  # them so). The empty package keeps the dependencies (the GPE firmware above, which mod_onu loads at run time).
endef

define KernelPackage/gpon-onu-drv/description
  FALC ON GPON ONU core driver (GTC/GPE/PLOAM datapath + UNI netdevs) for the
  Lantiq Falcon (PEB/PEF 98035) SFP ONT, ported from public 4.5.0 source to 6.12.
endef

MAKE_FLAGS += \
	$(KERNEL_MAKE_FLAGS) \
# ⭐ NO KCFLAGS AT ALL, AND NOTHING SUPPRESSED (2026-09-04). CONFIG_KERNEL_WERROR=y, so every
# warning in this package is a hard error and the build is clean under GCC 15.
#
# It started at 290 warnings in 13 classes with a blanket KCFLAGS="-Wno-error", which turned -Werror
# OFF for everything at once and is how they accumulated unseen. Closing them found four real
# defects, a malformed #include that had been in the tree since patch 310/440, and two MISSING CALL
# SITES that only became visible once symbol bindings were corrected.
#
# The last class to go was -Wframe-larger-than, and it was briefly suppressed by name on the
# argument that "the oracle has the same three frames at the same sizes". That argument was UNSOUND:
# it compared a multiset of frame SIZES and never checked the oracle's three belonged to the same
# functions (all three sit in unnamed .text). All three were then FIXED instead, and each had a
# concrete cause -- an ABI-sized object on the stack:
#     gpe_scheduler_queues_weight_refresh  1040 B  uint32_t queues[256]; removed, provably redundant
#     cli_gpe_omci_send                    1992 B  gpe_omci_msg (message[1980]) -> p_dev->io_buf
#     cli_gpe_tr181_counter_get            2104 B  two counter structs        -> p_dev->io_buf
# io_buf is what the ioctl path already passes these same handlers, and it is per-file-descriptor,
# so the fix costs no allocation and adds no failure path.
#
# ⛔ IF A WARNING REAPPEARS, FIND ITS CAUSE AND FIX IT. Do not re-add a blanket -Wno-error, and do
# not reach for a threshold: KCFLAGS lands BEFORE the kernel's own -Werror and
# -Wframe-larger-than=$(CONFIG_FRAME_WARN), so both are silently overridden there (measured -- the
# error text kept saying "larger than 1024" while our flag was present and losing). The per-package
# lever that does work is EXTRA_CFLAGS in src/Makefile.am, which is appended after KBUILD_CFLAGS.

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
	--with-procfs

$(eval $(call KernelPackage,gpon-onu-drv))
