#
# gpon-pon-watch — the PON diagnostics logger (pon_watch, C): what the stick says about its PON side, kept in /tmp and packed
# into ONE file, /tmp/pon_report.tgz, for the user to copy out or download from LuCI (GPON -> PON Logger).
#
# WHAT IT IS (the reference is src/pon_watch.c's header; the reader's guide every report carries is
#   files/usr/share/pon_watch/README.md, held to the code by port_scoping/scripts/logger_guide_check.py, gate 2hs):
#   · STARTS AT BOOT (S98, user decision 2026-09-15): the tester types nothing. `uci set pon_watch.main.enabled=0` (or
#     `/etc/init.d/pon_watch disable`) is the off-switch; files/pon_watch.init maps every UCI option to one command-line option.
#   · READ-ONLY ON THE UNIT: every `onu`/`optic` verb and register read is ONE FIO_ONU_CLI / FIO_OPTIC_CLI ioctl (the driver's own
#     reply bytes); the safety rules (clear-on-read registers, password verbs, the latch tier, getter shape) are enforced on any
#     verb plan it is given. No process is started per core tick.
#   · TIERS: core every tick, slow every minute (counters, /proc/driver dumps, the omci-ng status documents, the OMCI recording,
#     the MIB key), CHANGE when the provider's set-up has settled (static configuration -> change.log), the MIB (OUR omcid's
#     mib.json -> mib.log). BUILD.txt and the first pack come a minute after start. slow_divisor 0 turns the slow tier — and
#     the change and MIB tiers it carries — off; it then still runs ONCE per dark stretch, 5 minutes into it — the fibre-dark
#     baseline the readiness timeline needs (W1006) — and never while the fibre is lit.
#   · PERSONAL DATA ONLY WITH CONSENT (D12): pon_watch.main.collect_personal (the LuCI checkbox); off, every file is masked
#     before it is written, and a report file whose own INDEX.txt does not say it was made without consent is removed at the
#     start (omci-utils-ng's omng_report.h: the line's one spelling and the judge gh_issue reads it with — r684 part RV1). CREDENTIALS (serial digits, PLOAM password, LOID, LOID password, keys) are blanked by the logger
#     itself in BOTH modes (D38).
#   · ONE WAY FOR EACH SOURCE (W911, TASKS #658): the omci-ng documents go through omci-utils-ng's stripper LINKED IN
#     (libomng_strip.a + omng_strip.h, omci-utils-ng's Build/InstallDev; the schema compiled once per start); the identity
#     export's fields and their classes from its profile_fields.h (TASKS #734: profile.json's allow-list) and a custom profile's
#     options' classes, and THE validator their values pass, from the option registry LINKED IN (libomng_keys.a + gpon_keys.h:
#     each row's report column, gk_check; W1334 part G1b) and the identity grammar's decoder (omng_ident.h); every child starts
#     through omci-utils-ng's proc_spawn (libomng_proc.a + proc/proc.h: posix_spawn, never fork — W1012, W1021); the syslog comes
#     from logd's own stream over ubus (libubus); the MIB key from OUR omcid's omcid.json. The selftest is compiled only into the
#     host test build (-DPW_SELFTEST, port_scoping/scripts/pw_hostbuild.py): this package ships none of it.
#   · BOUNDED: /tmp is RAM — a size cap (cap_kb) and a reactive memory yield (mem_yield_kb: the history is given back while
#     MemAvailable is short, and on request through /var/run/pon_watch.yield before a big /tmp write).
# MENU PLACEMENT — Network -> GPON, not "Kernel modules": a KernelPackage would be prefixed `kmod-` and bound to
#   $(LINUX_VERSION), and this installs no module. It DEPENDS on +kmod-gpon-onu-drv (the driver it observes) and +omci-utils-ng
#   (the stripper library, its schema, omcid's documents, omng); omci-utils-ng-assist (omci_mib; omci_assist, the
#   report's assist.json) is optional.
# The history of this package (PKG_RELEASE 1-37) is git's: `git log -p -- package/gpon/gpon-pon-watch` in the OpenWrt tree.
#
include $(TOPDIR)/rules.mk

PKG_NAME:=gpon-pon-watch
PKG_VERSION:=2.0
PKG_RELEASE:=79
# W1334 part G1b (the second reader): what the logger COMPILES IN from omci-utils-ng's staging files — the stripper, proc_spawn,
# THE option validator with the registry (libomng_keys.a: a custom profile's report classes, every `uci show` value judged), the
# identity decoder and the tables' headers. A change of any re-prepares and rebuilds this package (include/package.mk rdep over
# PKG_FILE_DEPENDS): a registry change can no longer ship under an old logger. Gate 2ij (pkg_stale_check.py) reads this list
PKG_FILE_DEPENDS:=$(STAGING_DIR)/usr/include/gpon_keys.h $(STAGING_DIR)/usr/include/omng_ident.h \
	$(STAGING_DIR)/usr/include/profile_fields.h $(STAGING_DIR)/usr/include/omng_strip.h $(STAGING_DIR)/usr/include/omng_paths.h \
	$(STAGING_DIR)/usr/include/omng_report.h \
	$(STAGING_DIR)/usr/include/omng/proc/proc.h $(STAGING_DIR)/usr/include/omng/base/base.h \
	$(STAGING_DIR)/usr/lib/libomng_keys.a $(STAGING_DIR)/usr/lib/libomng_strip.a $(STAGING_DIR)/usr/lib/libomng_proc.a
PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=GPL-2.0-only

PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)

include $(INCLUDE_DIR)/package.mk

define Package/gpon-pon-watch
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=Fibre-day PON diagnostics logger (pon_watch)
  DEPENDS:=@(TARGET_lantiq_falcon||TARGET_lantiq_prx300||TARGET_cortina_saturn) +TARGET_lantiq_falcon:kmod-gpon-onu-drv +zlib +omci-utils-ng +libubus +libubox
endef

define Package/gpon-pon-watch/description
  A procd-started logger that writes a timestamped snapshot of the PON-side state to
  /tmp/pon_watch/<boot-tag>/ every N seconds: the PORT_REVIEW.md section 4 watch list
  (PLOAM/GTC/ranging, optic FSM and DDMI, LOS/LOL alarms, ToD, SyncE, PSM, dying-gasp
  config, GEM/T-CONT/LAN counters, queue and PE status), the /proc/driver/{onu,optic}
  dumps, /proc/interrupts, interface counters, a process table, and the kernel-log and
  syslog DELTAS since the previous snapshot, plus BUILD.txt (uname, module md5s, /proc/mtd,
  slot variables) once per boot. Read-only on the unit, and the rules that keep it so are
  enforced on any verb plan it is given (`pon_watch --help`, `--plan`, `--plan-dump`).
  Output is bounded and rotated because /tmp is RAM, and the whole tree is re-packed into
  /tmp/pon_report.tgz at each LuCI download, on SIGUSR1 and at a stop (and every 5 minutes
  while the slow tier is on) — the only thing anyone has to do is
  copy that file out (or download it from the LuCI page GPON -> PON Logger, which also says
  when the capture is ready). The archive starts with README.md, a reader's guide meant for
  a person or an AI assistant (/usr/share/pon_watch/README.md), and INDEX.txt (runs, ticks,
  files, the fibre timeline). BUILD.txt and the first pack come a minute after start, so the
  boot is not slowed. It never collects passwords or keys: the PLOAM password and
  the AES dekeys are refused in every verb plan, and kernel-log and syslog lines are redacted.
  Personal data (GPON serial, MAC and IP addresses, host names, LOID) is masked before it is
  written unless the user consents (pon_watch.main.collect_personal=1, or the LuCI checkbox).
  Every slow tick it also collects the omci-utils-ng status documents (/var/run/omci-ng/*.json):
  raw with consent, otherwise only their diagnostic fields, as the schema-driven stripper prints
  them — omci-utils-ng's omng_strip, linked in (the schema compiled once per start); if the
  stripper refuses a document, a one-line note is stored instead, never the raw file. The
  system log is read from logd directly (no logread process). When the provider's set-up has settled it also reads the static configuration
  (the change tier, kept in the run's change.log) and collects omcid's MIB (mib.json) into the run's mib.log (without consent
  the service structure kept, identity and addresses masked). Each pack also carries the identity the
  module shows the OLT as its export (profile.json: whole with consent, otherwise only what it is based
  on and the changes that hold no label value) and the identity library (library.json). Credentials are
  blanked by the logger itself in every mode.
endef

define Package/gpon-pon-watch/conffiles
/etc/config/pon_watch
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Configure
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CPPFLAGS) -I$(STAGING_DIR)/usr/include/omng $(TARGET_CFLAGS) -Wall -Wextra $(TARGET_LDFLAGS) \
		-DPW_VERSION='"$(PKG_VERSION)-$(PKG_RELEASE)"' \
		-o $(PKG_BUILD_DIR)/pon_watch $(PKG_BUILD_DIR)/pon_watch.c -lomng_strip -lomng_proc -lomng_keys -lubus -lblobmsg_json -ljson-c -lubox -lz
endef

define Package/gpon-pon-watch/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/pon_watch $(1)/usr/sbin/pon_watch
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/pon_watch.init $(1)/etc/init.d/pon_watch
	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_CONF) ./files/pon_watch.config $(1)/etc/config/pon_watch
	$(INSTALL_DIR) $(1)/usr/share/pon_watch
	$(INSTALL_DATA) ./files/usr/share/pon_watch/README.md $(1)/usr/share/pon_watch/
endef

$(eval $(call BuildPackage,gpon-pon-watch))
