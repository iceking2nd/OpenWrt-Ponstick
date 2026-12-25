#
# MA5671A port — CORE OVERRIDE of the packages feed's watchcat (2026-10-03, TASKS #543; DEVIATIONS §G "watchcat:
# hardware-watchdog reset first").
#
# WHAT: upstream's watchcat, built from the FEED's own files (src -> feeds/packages/utils/watchcat/files, a symlink, so a
#   `./scripts/feeds update` flows through) plus TWO patches:
#   · patches/001-reboot-stops-watchdog-feeding-first.patch (TASKS #543, #661): reboot_now reboots through the module's own
#     reboot, `omng reboot_unit --who watchcat --why <reason>` (omci-utils-ng src/common/omng_reboot.h: the kernel-log line naming
#     the requester, procd's feeding of /dev/watchdog stopped, the clean `reboot`, sysrq-b 20 s later), then, after
#     forcedelay >= 1, upstream's sysrq-b; upstream's plain `reboot &` only when omng cannot start (not this module's image);
#   · patches/002-no-default-ping-rule.patch (W911, 2026-10-25): /etc/config/watchcat ships with NO rule. The feed's default
#     (`ping_reboot` of 8.8.8.8 every 6h) would reboot this bridge-mode ONT every 6 hours — its management address has no
#     route to the internet. Until W911 the target's uci-defaults 95-watchcat-sfp deleted that rule at the first boot.
# WHY: only the kernel log survives a reboot, so the requester line is what names watchcat afterwards (#661); and on this board
#   a plain `reboot` has left the unit up (CLAUDE.md "The reset must be sysrq-b"), upstream's sysrq-b runs only
#   when forcedelay >= 1, and a wedged kernel ignores sysrq. With procd's feeding stopped, lantiq_wdt resets the SoC within its
#   30 s timeout whatever happens next (trial_rehearsal.py's "wdt" case measured 30.1 s on the spare, 2026-10-03).
# HOW IT OVERRIDES: a core package named like a feed package wins once the feed's link is gone — this tree ran
#   `./scripts/feeds uninstall watchcat` (2026-10-03); a fresh checkout never links it ("Not overriding core package"),
#   because include/scan.awk would otherwise prefer package/feeds/packages/watchcat over this one.
# WHY THIS SHAPE: the feed Makefile installs from ./files (the make cwd = this directory). Prepare copies src/ (the feed's
#   files) into $(PKG_BUILD_DIR) and applies patches/ there (package-defaults.mk Build/Prepare/Default, PKG_UNPACK=true); the
#   install below is the feed's own with ./files/ -> $(PKG_BUILD_DIR)/. It must be an `override define`: the feed Makefile
#   runs BuildPackage (which expands the install recipe) at its last line, so a define AFTER the include comes too late, and
#   GNU make ignores a later NON-override assignment of an override variable — the feed's own define. The test
#   (port_scoping/scripts/watchcat_reboot_test.sh) fails when the feed's install block changes, so this copy cannot drift.
# DROP IT when upstream's reboot_now no longer depends on reboot/sysrq alone: delete this directory and
#   `./scripts/feeds install watchcat`.
#

WATCHCAT_FEED := $(TOPDIR)/feeds/packages/utils/watchcat

override define Package/watchcat/install
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/watchcat.init $(1)/etc/init.d/watchcat
	$(INSTALL_DIR) $(1)/usr/bin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/watchcat.sh $(1)/usr/bin/watchcat.sh
	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/watchcat.config $(1)/etc/config/watchcat
	$(INSTALL_DIR) $(1)/lib/functions
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/watchcat.sh.functions $(1)/lib/functions/watchcat.sh
endef

include $(WATCHCAT_FEED)/Makefile

# call BuildPackage - OpenWrt buildroot signature
