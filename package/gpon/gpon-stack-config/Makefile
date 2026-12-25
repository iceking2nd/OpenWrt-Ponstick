#
# gpon-stack-config — the vendor init scripts, MIB tables and GPON UCI defaults (#325).
#
# ⭐ THE INIT SCRIPTS' START/STOP SEMANTICS DO NOT CHANGE BY BEING PACKAGED, and the mechanism is
#    worth knowing because the obvious worry is the wrong one.  Enabling is NOT done by the package
#    postinst: include/rootfs.mk:104-110 (prepare_rootfs) walks ./etc/init.d/* in the ASSEMBLED
#    rootfs and runs `rc.common <script> enable` for every file whose first line is
#    `#!/bin/sh /etc/rc.common`, unless its basename is in DISABLED_SERVICES.  That pass is
#    indifferent to whether the script arrived via files/ or via a package, and it runs after both.
#    The scripts here produce S11gpon_early, S21gpon, S23config_onu (+ K15config_onu), S33omcid.sh and S34load_ocal.sh; not
#    one START= line is touched by this package.
#    ⭐ #CLONE-DELTA(native bring-up) (TASKS #657 step B, W884 / W888 / W889 / W898; DEVIATIONS §G "The native bring-up"): the
#    GPON chain is ONE procd service, /etc/init.d/gpon (S21: `config_onu boot chain` = recover_goi, config_onu's init (omci_memory's
#    step went with the per-OLT memory, TASKS #672), optic, onu, the EEPROM reload; `config_onu boot lan` = pin_cfg, lan, lct, lan_link_mode — the EEPROM monitor, its
#    instance `eeprom` until TASKS #657 C6, runs inside omci_ngd since (W933), as ocal's server does —
#    pin_cfg, lan, lct, lan_link_mode), with its early half /etc/init.d/gpon_early (S11: unaligned SHOW + the EEPROM enable).
#    It replaced eleven scripts — sfp_eeprom_early, unaligned_action.sh, recover_goi.sh, optic.sh, onu.sh, sfp_eeprom.sh,
#    pin_cfg.sh, lan.sh, lct.sh, lan_link_mode and omci-utils-ng's omci_memory — and config_onu's start (`init`). config_onu
#    stays its own procd service (S23 / K15: the Save & Apply triggers, reload, stop). The code is omci-utils-ng
#    src/config_onu/boot/; `config_onu boot --plan` lists its steps. uci-defaults/97_gpon_native_boot removes the replaced
#    scripts' rc.d links an in-place package upgrade could leave. The order is the one #482 gave the scripts (#CLONE-DELTA(boot
#    order), 2026-09-27: stock2 ran the chain at S40-S89 — recover_goi 45, config_onu/optic 60, onu 61, sfp_eeprom 62, pin_cfg 63,
#    lan 64, lct 65, omcid 85, ocal 89 — ours right after S20network), each script's steps at its old place.
#    stock2's iop (94) is not shipped since TASKS #621 Step 4: a Save & Apply's VLAN recipe is config_onu's request to omci_ngd.
#    ⚠ NOT SHIPPED (D34, TASKS #618, 2026-10-15; DEVIATIONS §G "dead vendor init scripts not shipped" and the rows after it):
#    stock2's init.d mtsched.sh, fw_env.sh, ext-switch-reset.sh, dbc.sh, show_version.sh (not started on our image since
#    W534/W684 — and with them our uci-defaults 97_gpon_boot_services, which only removed their rc.d links), usock.sh (the
#    omci_usock_server root-command server, no client left — #610), led.sh + hotplug.d/gpon/10-net (this board has no LED),
#    the four board uci-defaults (goi-preconfig, sfp-pins-preconfig, synce_pins_preconfig, uci_disable_dying_gasp.sh — no
#    effect on this board), /etc/config/omci and /etc/uni2lan.cfg (no reader). Restore = the files back from git history.
#    ⚠ default_postinst (package/base-files/files/lib/functions.sh:401-410) ALSO runs
#      `"$i" enable` and `"$i" start` -- but only when IPKG_INSTROOT is empty, i.e. when someone
#      `apk add`s this on a RUNNING unit.  On the image build $root is set and only `enable` runs,
#      idempotently.  Installing it live starts omcid/onu/optic in list order, not START order.
#
# ⭐ CONFFILES ARE A REAL GAIN, NOT PARITY.  /etc/config/* is NOT preserved across sysupgrade today:
#    list_static_conffiles (package/base-files/files/sbin/sysupgrade:164-169) reads only
#    /etc/sysupgrade.conf and /lib/upgrade/keep.d/*, and the sole keep.d file (base-files-essential)
#    lists ten paths, none of them under /etc/config.  Declaring them here is what makes the
#    per-unit values survive: under CONFIG_USE_APK the list becomes
#    lib/apk/packages/<pkg>.conffiles_static with a sha256 per file
#    (include/package-pack.mk:579-586), and sysupgrade backs up the ones whose checksum CHANGED.
#    ⇒ an untouched stub goi_config is correctly not backed up; a recovered real one is.
#
# ⛔ etc/config/goi_config IS A STUB AND MUST STAY ONE.  It is per-unit laser calibration recovered
#    from that unit's own U-Boot env by `config_onu boot chain`'s step R (recover_goi.sh's pipeline, run by /etc/init.d/gpon).  NEVER put a real one in this
#    package and never copy one between units -- losing it means the laser never fires.
#
# ⭐ etc/optic/ (six files) ARE VENDOR ROOTFS FILES THAT WERE MISSING UNTIL r534 (2026-09-22, Task #410): the optic table CSVs
#    that `optic config_apply` (now `config_onu boot chain`'s step O) reads: goi_table_rssi1490_corr.csv and goi_table_text_corr.csv
#    are GENERIC and come only from the rootfs (byte-identical on the live unit and in the community image); laser_ref/_base,
#    vapd_bd and goi_age are vendor DEFAULTS that step R (recover_goi) overwrites from THIS unit's goi_config tarball
#    (goiupgrade.conf lists exactly those four + etc/config/goi_config). All are the vendor's own bytes taken from the community
#    rootfs (mtimes 2022-01-28 / 2022-03-21 preserved by $(CP)), not from either of our units.
#    ⚠ NOT SHIPPED (TASKS #657 A3, W883 §4.4 / §7; DEVIATIONS §G "dead donor files not shipped"): etc/me171 (stock2's three OMCI
#    lines for vlanexec.sh's me171create — no reader since #632 N2.4: vlan_injector carries the same messages, vi_str.c) and
#    etc/mib.ini (not a donor file, not one of the 37 templates; omcid's start always names a template). Restore = git history.
#
# ⛔ etc/init.d/esi and etc/init.d/ssb_check.sh ARE DELIBERATELY ABSENT.  The firmware author
#    disabled both; shipping them would auto-enable them via the rootfs.mk pass above.
#
# ⚠ etc/mibs/*.ini are NOT conffiles.  They are data tables SELECTED by a uci
#   option rather than edited, and pinning 37 of them across upgrades would defeat any future fix.
#
# stock2's lib/falcon.sh is not shipped since TASKS #658 D3 (one way): the MAC derivation is omng_mac.h's (`config_onu mac`,
#   90-gpon-network; the monitor), the board facts are config_onu's, and rpcd reads the release file — DEVIATIONS §G.
#
include $(TOPDIR)/rules.mk

PKG_NAME:=gpon-stack-config
PKG_VERSION:=7.5.1
PKG_RELEASE:=10
PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=proprietary

PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)
# the list the pages offer of the MIB templates is made here, by the page backend's own code (mib_templates.uc)
MIB_LIST_SRC:=$(TOPDIR)/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon
PKG_FILE_DEPENDS:=$(MIB_LIST_SRC)
PKG_BUILD_DEPENDS:=ucode/host

include $(INCLUDE_DIR)/package.mk

define Package/gpon-stack-config
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=Lantiq GPON init scripts, OMCI MIB tables and UCI defaults
  # +omci-utils-ng (TASKS #657 A2, W887 §2.3): every init script here runs its programs (config_onu, sfp_i2c, omcid, …) by
  # absolute path — selecting this package alone used to build an image whose boot scripts exec absent programs.
  # (W911, W904 F6: no +gpon-stack-bin — none of these files names one of its scripts; omci-utils-ng, their consumer, depends on
  # it — and no +gpon-stack-firmware — the driver that loads it, kmod-gpon-onu-drv, depends on it)
  DEPENDS:=@TARGET_lantiq_falcon \
	+kmod-gpon-onu-drv +kmod-gpon-optic-drv +kmod-gpon-sfp-i2c-drv +omci-utils-ng
  # (no DEFAULT since W911: luci-app-gpon, its consumer, selects it — and `DEFAULT y if kmod-gpon-onu-drv` beside these selects
  # was a kconfig recursive dependency, printed at every config pass)
endef

define Package/gpon-stack-config/description
  The module's boot-time configuration: the GPON bring-up service /etc/init.d/gpon (S13; its early half gpon_early, S00, ends with the laser's set-up —
  the code is omci-utils-ng's `config_onu boot`), omcid.sh (14), config_onu's procd service
  (S21 / K15: one transaction per Save & Apply on a /etc/config/gpon, network or sfp_pins change), the LCT address gpon_lct (21) and
  load_ocal.sh (37), the OMCI MIB tables omcid selects between, the gpon optic hotplug handler, the GPON uci-defaults, and
  the GPON UCI files. gpon's instance `eeprom` is the EEPROM monitor (reloaded on an /etc/config/sfp_eeprom change);
  gpon_early makes the emulated EEPROM readable right after the driver loads. The UCI files are conffiles, so a
  provisioned identity or a recovered goi_config survives sysupgrade.
  The vendor's files it installs (the OMCI MIB templates, the optic defaults and tables and goiupgrade.conf) are not part
  of this package's source or licence: scripts/fetch-vendor-files.py supplies them from a copy
  of the module's original firmware.
endef

define Package/gpon-stack-config/conffiles
/etc/config/gpon
/etc/config/goi_config
/etc/config/goi_defaults
/etc/config/nmea
/etc/config/sfp_eeprom
/etc/config/sfp_pins
/etc/config/synce
/etc/config/synce_pins
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/ 2>/dev/null || true
endef

define Build/Configure
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) -Os $(PKG_BUILD_DIR)/sfp_hw_a0.c -o $(PKG_BUILD_DIR)/sfp_hw_a0
	$(STAGING_DIR_HOSTPKG)/bin/ucode ./mib_templates.uc $(MIB_LIST_SRC) ./files/etc/mibs > $(PKG_BUILD_DIR)/mib_templates.json
endef

# $(CP) throughout, for the same reason as gpon-stack-bin: it preserves mode and timestamp.  INSTALL_CONF would also
# force /etc/config/* to 0600, which is a change from today's 0644 -- see W286 §4 R5.
define Package/gpon-stack-config/install
	$(INSTALL_DIR) $(1)/etc
	$(CP) ./files/etc/init.d $(1)/etc/
	$(CP) ./files/etc/mibs $(1)/etc/
	$(INSTALL_DIR) $(1)/usr/share/omci-ng
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/mib_templates.json $(1)/usr/share/omci-ng/
	$(CP) ./files/etc/config $(1)/etc/
	$(CP) ./files/etc/optic $(1)/etc/
	# /etc/goiupgrade.conf (stock2's bytes): the list goi_store_uboot.sh packs into U-Boot's goi_config. Missing until r586
	# (found on the r585 bench boot, 2026-09-28): without it the script packed an EMPTY archive and still wrote it — LuCI's
	# "Store calibration" (only offered when U-Boot holds none) reported success with nothing stored, and omcid's OLT software
	# download path (now blocked by the #485 guard) would have replaced this unit's only calibration copy with nothing.
	$(CP) ./files/etc/goiupgrade.conf $(1)/etc/
	# stock2 donor (2026-09-23): the gpon hotplug handler (optic goi_age; the LED one, 10-net, is not shipped since #618) and our
	# GPON uci-defaults: 97_gpon_native_boot alone (stock2's four board ones are not shipped since #618; 96_gpon_identity — the
	# D17 migration of a pre-r604 configuration — left with TASKS #658 D2, W911). The configuration migrations 96_gpon_native_config
	# (#620), 96_gpon_olt_requests (#622) and 98_gpon_six_pe (#540) are rows of THE migration table since W927 (TASKS #657 D3,
	# with the renames to 7.5.1's option names): omci-utils-ng's /usr/libexec/omci-ng/gpon_config_migrate, run once per image by
	# its uci-defaults 96_gpon_config_migrate AND after every `omng unit_env restore` (a uci-defaults script never sees a restore).
	# stock2's /etc/config/ucitrack `config gpon / list init config_onu` (a LuCI change to /etc/config/gpon runs
	# `config_onu reload`) and our two #465 entries (W518: a network change runs it too, so the LCT address reaches the
	# U-Boot env; an sfp_eeprom change runs `sfp_eeprom.sh reload` = SIGHUP to the sfp_i2c daemon — /etc/init.d/gpon's reload since
	# TASKS #657 step B) shipped as
	# /usr/share/ucitrack/gpon-*.json until W534 (TASKS #469): config_onu's are registered by its own service_triggers
	# since TASKS #621 Step 4 (gpon, network, sfp_pins; by /etc/init.d/lan_link_mode's from W534 until then),
	# the sfp_eeprom one by /etc/init.d/gpon's own service_triggers (sfp_eeprom.sh's until TASKS #657 step B; procd services —
	# ucitrack skips procd scripts) — no
	# ucitrack work at S80 for them.
	$(INSTALL_DIR) $(1)/etc/hotplug.d
	$(CP) ./files/etc/hotplug.d/gpon $(1)/etc/hotplug.d/
	$(INSTALL_DIR) $(1)/etc/uci-defaults
	$(CP) ./files/etc/uci-defaults/* $(1)/etc/uci-defaults/
	# #CLONE-DELTA(gpio base) (TASKS #550): stock2's gpio_setup.sh + gpio_num (SoC pin -> this kernel's sysfs number); left out
	# of gpon-stack-bin by stock2_payload.py (OURS_SCRIPT). DEVIATIONS §G. A command a person runs (no program of ours does
	# since W908): /usr/sbin (TASKS #657 D1, OpenWrt's layout; /etc/profile.d/30-gpon-path.sh, which put the vendor directory on
	# a login shell's PATH, left with it — every GPON command is on the default PATH; its vendor-path compatibility symlink went
	# with W941).
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) ./files/usr/sbin/gpio_setup.sh $(1)/usr/sbin/
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/sfp_hw_a0 $(1)/usr/sbin/
endef

$(eval $(call BuildPackage,gpon-stack-config))
