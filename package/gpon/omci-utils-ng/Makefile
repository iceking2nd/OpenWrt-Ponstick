#
# omci-utils-ng — OUR GPON helpers, built from source into the image (D16, TASKS #463; one program since #492, D29).
#
# ⭐ USER DECISION (D16, 2026-09-25 night): "our image should run it, and it should have our version of the omci-utils,
#    not the drop-in replacement." The image ships none of Wake's helpers (port_scoping/scripts/stock2_payload.py leaves them out
#    of gpon-stack-bin). Since TASKS #492 (user, 2026-09-29: musl, "we can even create a single binary") every tool is an applet
#    of ONE static musl program, /usr/sbin/omng, reached through a symlink in OpenWrt's layout (TASKS #657 D1, W932: the
#    administrator commands /usr/sbin/{config_onu,onu,optic,otop,gtop,ocal,…}, the internal programs /usr/libexec/omci-ng/{monitor,
#    omci_hook}). OUR omcid (TASKS #375, 2026-10-14) is its own musl program at /usr/sbin/omcid, with
#    lib_hook's code compiled in (TASKS #608 item 1) — no lib_hook.so file and no uClibc in the image any more. It is DYNAMIC
#    since the libuci / libubus step (2026-10-14, DECISIONS D32(b)): it links OpenWrt's libuci, libubus and libubox (UCI
#    in-process, netifd's ifup over ubus, the network.interface listener) — hence the three DEPENDS below, which also order
#    their staging headers / libraries before this package's compile (src/omcid/tool.mk reads them from TARGET_STAGING) and
#    satisfy package-pack's shared-library dependency check. gh_issue (TASKS #764, W1274: the GitHub issue backend, below) is
#    DYNAMIC for its TLS: a libuclient caller (TASKS #777 R2, W1281: the image's one HTTP client) linking libuclient + libubox;
#    libuclient dlopen()s libustream-ssl — hence +libuclient +libustream-mbedtls (the image's one ustream-ssl provider; a build
#    choosing another provider names it here; both libraries carry this tree's patches: no request to a refused certificate,
#    Content-Length bodies, fd-mode upload resume — package/libs/{uclient,ustream-ssl}/patches) — and +zlib: gh_issue reads the
#    report's own INDEX.txt from the bytes it sends (src/common/omng_report.h, r684 part RV1; the logger links zlib already, so the
#    image gains no library). omci_ngd subscribes to omcid's ubus events through libubus /
#    libubox; it is an omng applet with both linked STATICALLY into omng since TASKS #663 (W938: one copy of the code it shares
#    with the commands; a static start costs 2.6 ms, a dynamic one with libraries 13.8 ms — W828; from TASKS #632 N2.7 to #663 it
#    was its own dynamic program). The ubus package builds libubus.a for it (package/system/ubus/patches/100-libubus-static.patch);
#    the staging archives come with the libubus / libubox DEPENDS below. The static applets that ask omcid — omci_pipe and
#    omci_simulate (W914, TASKS #658 D3: omcid's command line is its ubus method `cli`, the FIFO pipe gone), vlan_injector,
#    omci_rules and the monitor — run the `ubus` command line (src/common/omng_ubus.c): hence +ubus. Two procd services,
#    both ENABLED:
#      /etc/init.d/omci_ngd  START=21, right after /etc/init.d/gpon (makes /var/run/omci-ng/ before omcid.sh at 33; TASKS #632
#                            W832: no stats page any more — omcid counts its OMCI messages in its own memory and publishes
#                            omci_stats.json). THE SUPERVISOR since TASKS #657 C6 (W933): it also runs the EEPROM monitor
#                            (`sfp_i2c -a` until then) and ocal's pipe server on threads of its own; the applets `ocal` and
#                            `sfp_i2c -a` only say so (one way to run each)
#      /etc/init.d/monitor   START=97 (stock2's slot; stock2 ships its script unlinked, our image runs it — D16)
#    The recipe runs are omcid's own (TASKS #632 N2.2 / N2.3). Design and measurements: port_scoping/omci_utils/DESIGN_OMNG_492.md.
#
# SOURCE: the omci-utils-ng tree of the main repository (../../omci-utils-ng from the openwrt checkout), taken from its
#   COMMITTED state — `git archive <commit> omci-utils-ng` — never the working tree: agents edit that tree while images are
#   built, and an image must not carry half of an edit. So COMMIT omci-utils-ng before building an image; the commit is
#   recorded in the image at /usr/share/omci-ng/SOURCE. <commit> (W1438 BLS3) is the LAST commit that changed omci-utils-ng
#   or lang_repack (the two trees the release ships from that commit, release_record.py SHIPPED_MAIN), not HEAD: their
#   trees there ARE HEAD's (checked below, else HEAD), so the image is the same — but a commit that touches neither (a doc,
#   a ledger, a translation, a tool of port_scoping) no longer changes SOURCE, the package, the image's apk database and so
#   every stamped test row that copies the rootfs (r687: 7 omci-utils-ng + 16 luci rows re-ran, ~530 + ~550 s, for
#   0f1a36fce, a port_scoping-only commit). The source overlay zip (make_overlay_zip.sh) stages the tree
#   into ./src/ of this package; when ./src/Makefile exists it is used instead (no git there).
#   PKG_FILE_DEPENDS hashes the working tree into the prepare stamp — a conservative trigger; bless.sh cleans and
#   recompiles this package every time anyway.
#
# 🔴 RSTRIP:=: — `make release` already strips the program (src/omng/tool.mk: `$(STRIP) -o omng omng.full`); OpenWrt's
#   rstrip (sstrip + patchelf, include/package-pack.mk) would rewrite the bytes again. Kept byte-for-byte as built, so
#   the image's files can be compared with a release build of the same tree.
#
# ⚠ omcid: stock2's vendor ELF left gpon-stack-bin (port_scoping/scripts/stock2_payload.py REPLACED_BIN), so ONLY this package
#   claims the name omcid; omcid.sh (gpon-stack-config) starts it (no argv: omcid reads UCI itself since #619). Its fidelity record:
#   port_scoping/omcid_build/OMCID_FIXES.md (every knowing difference from stock2's omcid) + DEVIATIONS §G "our omcid".
#
# ⛔ `make package/gpon/omci-utils-ng/compile` also compiles its DEPENDS closure — gpon-stack-bin and the GPON driver kmods — and a
#   driver whose patches/ changed is RE-PREPARED (build_dir rewritten). Never run it while an agent wave reads the driver build_dir
#   (CLAUDE.md PROCESS 3; LESSONS F.51: it re-applied three agents' half-finished patches under them, 2026-09-25).
#
include $(TOPDIR)/rules.mk

PKG_NAME:=omci-utils-ng
PKG_VERSION:=1.0
PKG_RELEASE:=34
PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=GPL-2.0-only
PKG_LICENSE_FILES:=LICENSE

OMCI_NG_SRC:=$(if $(wildcard $(CURDIR)/src/Makefile),$(CURDIR)/src,$(abspath $(TOPDIR)/../../omci-utils-ng))
OMCI_NG_REPO:=$(if $(wildcard $(CURDIR)/src/Makefile),,$(abspath $(TOPDIR)/../..))
PKG_FILE_DEPENDS:=$(OMCI_NG_SRC)/Makefile $(OMCI_NG_SRC)/lib $(OMCI_NG_SRC)/src
PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)
RSTRIP:=:

include $(INCLUDE_DIR)/package.mk

define Package/omci-utils-ng
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=omci-utils-ng: GPON helpers, one multi-call program /usr/sbin/omng (config_onu, monitor, pipes, sfp_i2c, vlan_injector, …) + omci_ngd + our omcid
  DEPENDS:=@(TARGET_lantiq_falcon||TARGET_lantiq_prx300||TARGET_cortina_saturn) \
	+TARGET_lantiq_falcon:gpon-stack-bin \
	+TARGET_lantiq_falcon:kmod-gpon-onu-drv \
	+TARGET_lantiq_falcon:kmod-gpon-optic-drv \
	+libuci +libubus +libubox +ubus +libuclient +libustream-mbedtls +libmbedtls +zlib
endef

# W892 (TASKS #657 A5; W887 §2.2-2.4; DESIGN_657_NATIVE_TOPOLOGY.md §2 "the assist split"): the Connection Assistant, the MIB
# viewer, the QoS read-back, the knowledge base of makers and the agent API's write verbs — every ucode
# program of omci-utils-ng (W911: the stripper's ucode twin is no longer shipped, so this package alone needs the ucode runtime) —
# are their own package, SHIPPED BY DEFAULT and DESELECTABLE for a build without them (W887 §2.2). Without it: `omng mib` says the
# MIB viewer is not installed (rc 2) and the LuCI pages answer 'not_installed' (luci.gpon). (TASKS #672: the service model, the
# compatibility engine, the provider profiles and the per-OLT memory are deleted; the services are omcid's Service Map.) The
# ucode modules only these programs import (math: diagnose.uc; digest: mib.uc; uci; ubus: diagnose.uc, mib.uc) are ITS
# dependencies.
define Package/omci-utils-ng-assist
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=omci-utils-ng-assist: the Connection Assistant, the MIB viewer and the agent API (ucode)
  # `omci-utils-ng` without '+' (W911): a dependency, not a select — with the DEFAULT below a select made a kconfig recursive
  # dependency ("omci-utils-ng-assist default is visible depending on PACKAGE_omci-utils-ng … selected by omci-utils-ng-assist",
  # printed at every config pass). The package still records omci-utils-ng as its runtime dependency.
  # +rpcd-mod-ucode: the agent API's HTTP door, rpcd's ucode object omci.agent (TASKS #669)
  DEPENDS:=omci-utils-ng +ucode +ucode-mod-fs +ucode-mod-uci +ucode-mod-math +ucode-mod-digest +ucode-mod-ubus +rpcd-mod-ucode
  DEFAULT:=y if PACKAGE_omci-utils-ng
endef

define Package/omci-utils-ng/description
  One static musl program, /usr/sbin/omng, whose applets replace the stock2 GPON helpers at their paths: config_onu,
  monitor, omci_pipe (omcid's command line, through its ubus method cli), ocal_pipe, omci_simulate, sfp_i2c, omci_hook,
  omci_trace, omci_ngd (libubus / libubox linked in: the driver events and the live sampler, following omcid's ubus
  events; it also runs the SFP EEPROM monitor and the optical calibration server); OUR OMCI daemon omcid (musl, linking
  libuci / libubus / libubox; the OMCI trace and stats inside, and the Service Map of the services the OLT set up);
  the procd services for omci_ngd and monitor.
  Status documents: /var/run/omci-ng/*.json and their schema; the personal-data stripper the logger links (D12) is
  installed into the staging dir only (libomng_strip.a, Build/InstallDev).
endef

define Package/omci-utils-ng-assist/description
  The optional ucode half of omci-utils-ng: the Connection Assistant (omci_assist: diagnosis from omcid's Service Map,
  one-click fixes), the MIB viewer (omci_mib, `omng mib`), the provider-limit read-back (omci_qos_prov), the knowledge
  base of makers and the agent API's write verbs. Without it the ONT works; the LuCI pages that use it say it is not
  installed.
endef

ifneq ($(OMCI_NG_REPO),)
define Build/Prepare
	rm -rf $(PKG_BUILD_DIR)
	mkdir -p $(PKG_BUILD_DIR)
	c=$$$$(git -C $(OMCI_NG_REPO) log -1 --format=%H HEAD -- omci-utils-ng lang_repack); \
	{ [ -n "$$$$c" ] && git -C $(OMCI_NG_REPO) diff --quiet "$$$$c" HEAD -- omci-utils-ng lang_repack; } || c=HEAD; \
	git -C $(OMCI_NG_REPO) archive --format=tar "$$$$c" omci-utils-ng | tar -xf - --strip-components=1 -C $(PKG_BUILD_DIR) && \
	printf 'omci-utils-ng %s-r%s from git %s (tree %s)%s\n' '$(PKG_VERSION)' '$(PKG_RELEASE)' \
		"$$$$(git -C $(OMCI_NG_REPO) rev-parse --short=12 "$$$$c")" "$$$$(git -C $(OMCI_NG_REPO) rev-parse --short=12 "$$$$c:omci-utils-ng")" \
		"$$$$(git -C $(OMCI_NG_REPO) diff --quiet HEAD -- omci-utils-ng || echo ' — the working tree had UNCOMMITTED changes, not built')" \
		> $(PKG_BUILD_DIR)/SOURCE
endef
else
define Build/Prepare
	rm -rf $(PKG_BUILD_DIR)
	mkdir -p $(PKG_BUILD_DIR)
	cd $(OMCI_NG_SRC) && tar -cf - --exclude=./build --exclude='__pycache__' . | tar -xf - -C $(PKG_BUILD_DIR)
	echo 'omci-utils-ng $(PKG_VERSION)-r$(PKG_RELEASE) from the overlay source (package src/)' > $(PKG_BUILD_DIR)/SOURCE
endef
endif

define Build/Configure
endef

# The toolchain is used as a bare compiler/linker (-nostdinc -nostdlib, the Makefile's header); the same names the
# release build uses (mips-openwrt-linux-gcc -> mips-openwrt-linux-musl-gcc).
OMNG_OUT:=$(PKG_BUILD_DIR)/build/mips
# the applets: the administrator commands (/usr/sbin/<name>) and the internal programs run only by procd / omcid
# (/usr/libexec/omci-ng/<name>: the monitor, omci_hook) — TASKS #657 D1 (W932), OpenWrt's layout. The vendor's /opt/lantiq/bin
# is not on the image: its compatibility symlinks (D1 to r665) were removed by W941 (the user, 2026-10-27) — one way of naming
# each program; gate 2kr (port_scoping/scripts/opt_lantiq_check.py) fails a recipe or a rootfs that makes the directory again.
# omci_usock_server is NOT an applet any more (TASKS #610 / #618, 2026-10-15): the root-command server on /tmp/omci_usock had
# no client left (our omcid uses libuci / libubus), so the applet, its symlink and usock.sh left the image; stock2_payload.py
# keeps the vendor ELF out of gpon-stack-bin (REPLACED_BIN). DEVIATIONS §G "usock server removed".
# onu (TASKS #589, W761 §12.4): OUR omng applet replaces the vendor `onu` ELF (the driver CLI a person,
# rpcd and BUILD.txt's flash-register line call); the vendor copy is dropped from gpon-stack-bin by stock2_payload.py.
# optic otop gtop omci_simulate gexdump ocal (TASKS #589 COMPLETE, W761 §12.5/§12.6, W792/W793): OUR omng applets replace the
# last six vendor CLI ELFs; the vendor copies are dropped/replaced by stock2_payload.py.
# omci_ngd: an applet again since TASKS #663 (W938) — libubus / libubox linked statically into omng (from TASKS #632 N2.7 to #663
# it was its own dynamic program)
# vlan_injector and omci_rules left with the recipe executor and the rules engine (TASKS #672 Part 2, W975/W976)
OMNG_SBIN_APPLETS:=config_onu omci_pipe ocal_pipe sfp_i2c omci_trace onu optic otop gtop omci_simulate gexdump ocal omci_ngd
OMNG_LIBEXEC_APPLETS:=monitor omci_hook
ifdef CONFIG_TARGET_cortina_saturn
OMNG_MAKE_EXTRA:=ARCHFLAGS="-march=mips1 -mtune=mips1 -mno-mips16 -msoft-float -EL -mabi=32 -D_GNU_SOURCE= -Wno-sign-compare" LDSTATIC="-Wl,--gc-sections -Wl,-z,noexecstack -Wl,--build-id=none" LTO=0
else
OMNG_MAKE_EXTRA:=
endif

define Build/Compile
	$(MAKE) -C $(PKG_BUILD_DIR) release \
		CROSS=$(TARGET_CROSS) \
		STAGING_DIR=$(STAGING_DIR) \
		TOOLCHAIN=$(TOOLCHAIN_DIR) \
		TARGET_STAGING=$(STAGING_DIR) \
		$(OMNG_MAKE_EXTRA)
	# omcid: dynamic, NEEDED = libuci + libubus + libubox (+ libc.so / libc.so.6); anything else is a packaging error
	$(TARGET_CROSS)readelf -dW $(OMNG_OUT)/omcid.stripped | grep -q 'NEEDED.*libubus\.so' || { echo "omci-utils-ng: $(OMNG_OUT)/omcid.stripped does not link libubus (a stale static build?)" >&2; exit 1; }
ifndef CONFIG_TARGET_cortina_saturn
	# omng (TASKS #663): static on musl — no PT_INTERP, so no NEEDED — and it carries the omci_ngd applet with libubus linked in
	! $(TARGET_CROSS)readelf -lW $(OMNG_OUT)/omng | grep -q INTERP || { echo "omci-utils-ng: $(OMNG_OUT)/omng is not static" >&2; exit 1; }
endif
	# gh_issue (TASKS #764, #777 R2): dynamic, NEEDED = libuclient + libubox + libz + libmbedcrypto (+ libc)
	$(TARGET_CROSS)readelf -dW $(OMNG_OUT)/gh_issue.stripped | grep -q 'NEEDED.*libuclient\.so' || { echo "omci-utils-ng: $(OMNG_OUT)/gh_issue.stripped does not link libuclient" >&2; exit 1; }
	# boot_readahead (TASKS #876): dynamic, NEEDED = libc only — preinit starts it, before anything but the root is mounted
	$(TARGET_CROSS)readelf -dW $(OMNG_OUT)/boot_readahead.stripped | grep -o 'NEEDED.*' | tr -s ' ' | grep -qE '^NEEDED\) Shared library: \[libc\.so(\.6)?\]' || \
	  { echo "omci-utils-ng: $(OMNG_OUT)/boot_readahead.stripped is not a dynamic program of libc alone" >&2; exit 1; }
	# (W1441 part FL: omng carries omci_ngd and libubus)
	test "$$$$($(TARGET_CROSS)nm $(OMNG_OUT)/omng.full | grep -cwE '[Tt] (omng_omci_ngd_main|ubus_handle_data)')" = 2 || \
	  { echo "omci-utils-ng: $(OMNG_OUT)/omng.full lacks the omci_ngd applet or libubus (a build from before TASKS #663?)" >&2; exit 1; }
endef

# TASKS #498 §14.6 / #657 A6 — the image's identity, /etc/peterpon_release: omng, pon_watch and the LuCI pages read it, so the
# package every reader depends on writes it (luci-app-gpon did until 2026-10-24). bless.sh exports the values and rebuilds this
# package at every bless (BLESS_PKGS); a build outside a bless says "dev". The repository URL is set below (the public repo, 2026-11-13).
PETERPON_LABEL ?= dev r704
# The vendor userland's version, the "IOP version" the LuCI pages show: stock2's falcon_version_get constant (the donor's
# /lib/falcon.sh echoed it; rpcd luci.gpon reads it HERE since TASKS #658 D3 / W909, falcon.sh leaving the image).
PETERPON_IOP_VERSION := Final_v2021_12_28_c2 / $(shell date +%Y.%m.%d)
# the public source repository: the About page's "Source code" link (a placeholder while empty; the user, 2026-11-13: the repo is public)
PETERPON_REPO_URL ?= https://github.com/metal-stress/peter-pon-openwrt-falcon
# TASKS #764 (W1274): the GitHub OAuth app's CLIENT ID for the device-flow login of the report form (gh_issue). PUBLIC by design:
# the device flow has no client secret, and none is in the firmware. The app is the user's (metal-stress); gh_issue posts issues
# to PETERPON_REPO_URL's repository. Empty = the report form has no login (it offers only the prefilled link)
PETERPON_GH_CLIENT_ID ?= Ov23lim3zMZaPHRAA2FP
# W1337: the file's keys, in its order — written by THE writer, src/common/release_write.sh, which takes each value from the
# ENVIRONMENT (hence the export: no value passes through a quoted command line) and writes it in os-release(5) syntax, KEY="VALUE",
# with ", \, $ and ` backslash-escaped and a line break refused (the build stops); omng_release.c reads exactly that syntax.
# Proof: port_scoping/scripts/release_syntax_check.py --tree <this tree> runs the writer with this key list and reads it back.
PETERPON_NAME := Peter-Pon
PETERPON_REVISION = $(PETERPON_LABEL)
PETERPON_RELEASE_KEYS := PETERPON_NAME PETERPON_REVISION PETERPON_BUILD_DATE PETERPON_DEVIATIONS PETERPON_FIXES PETERPON_REPO_URL \
	PETERPON_IOP_VERSION PETERPON_GH_CLIENT_ID
export $(PETERPON_RELEASE_KEYS)

define Package/omci-utils-ng/install
	# ONE program, every tool an applet (TASKS #492, D29): /usr/sbin/omng + a RELATIVE symlink per applet in OpenWrt's layout
	# (TASKS #657 D1; relative so the staging rootfs resolves them inside itself). config_onu and sfp_i2c write the U-Boot env
	# only when /proc/self/exe IS /usr/sbin/omng (src/common/omng_paths.h, the C path registry).
	$(INSTALL_DIR) $(1)/usr/sbin $(1)/usr/bin $(1)/usr/libexec/omci-ng $(1)/etc/init.d
	$(INSTALL_BIN) $(OMNG_OUT)/omng $(1)/usr/sbin/omng
	$(INSTALL_DIR) $(1)/etc
	sh $(PKG_BUILD_DIR)/src/common/release_write.sh $(1)/etc/peterpon_release $(PETERPON_RELEASE_KEYS)
	$(foreach b,$(OMNG_SBIN_APPLETS),$(LN) omng $(1)/usr/sbin/$(b);)
	$(foreach b,$(OMNG_LIBEXEC_APPLETS),$(LN) ../../sbin/omng $(1)/usr/libexec/omci-ng/$(b);)
	# OUR omcid (TASKS #375): its own program, not an applet
	$(INSTALL_BIN) $(OMNG_OUT)/omcid.stripped $(1)/usr/sbin/omcid
	# TASKS #764 (W1274; port_scoping/a4_specs/W1274_github_issue_backend.md): the GitHub issue backend — its own DYNAMIC program
	# (HTTPS through libuclient, W1281), run by rpcd luci.gpon gh_* and `omng agent issue`; its ONLY trust anchors
	# (gh_issue_ca.pem: the roots that chain github.com / api.github.com + one documented fallback). The owner's GitHub login it
	# stores (/etc/omci_github.token, 0600) is in NO keep.d list: neither a sysupgrade nor a configuration backup carries it
	$(INSTALL_BIN) $(OMNG_OUT)/gh_issue.stripped $(1)/usr/libexec/omci-ng/gh_issue
	# TASKS #876 (W1454 part BO): the boot's read-ahead on CPU 1 — its own small DYNAMIC program, started by the falcon base-files'
	# /lib/preinit/01_boot_readahead with the list the image build writes (/usr/share/boot_readahead.list: falcon.mk's
	# Image/mkfs/erofs). The root's boot order list (target/linux/lantiq/image/erofs-boot-order.txt) names this path: renaming it
	# fails the image build until the list follows
	$(INSTALL_BIN) $(OMNG_OUT)/boot_readahead.stripped $(1)/usr/sbin/boot_readahead
	$(INSTALL_DIR) $(1)/usr/share/omci-ng
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/gh_issue/files/gh_issue_ca.pem $(1)/usr/share/omci-ng/gh_issue_ca.pem
	# TASKS #694 / #695 / #734 (W1091, W1189 §1.2): the persona library OUR omcid reads at every configuration load
	# (src/omcid/omcid_library.h: devices = stock ONT models, stacks = an OMCI software family; the device templates beside it) —
	# the same package as omcid. ONE file, library format 3: build/personas.json, merged by src/presets/lib_dist.py from the
	# fragments (stacks.json, devices.d/, labels.json) at `make release`, the provenance texts dropped — never a fragment. The
	# owner's changes are gpon.onu options and his custom profile (a gpon section u_NAME); an installed model is ONE document
	# /etc/omci-ng/models/x_<name>.json (`omng profile import`: its model, rows and template inline; src/omcid/omcid_library.h
	# OMCID_LIB_LOCAL_DIR), kept by sysupgrade with /etc/omci-ng/. Gate 2kw (port_scoping/scripts/gate_persona_installed.py
	# --source) reads these lines
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/persona
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/build/personas.json $(1)/usr/share/omci-ng/personas.json
	# W1446 ED1: the custom-profile editor's schema (src/presets/profile_schema.py: the statements a profile document may carry,
	# generated from the compiler's and the loader's registries; luci.gpon profile_schema serves it)
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/build/profile_schema.json $(1)/usr/share/omci-ng/profile_schema.json
	# W1303: each OEM table document is its own file, named by its OEM binary's sha256; omcid reads only the one the persona in
	# force names (missing = no model persona, said in omcid.json persona.base.table). Gate 2kw clause T checks every one ships.
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/oem_tables
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/build/oem_tables/*.json $(1)/usr/share/omci-ng/oem_tables/
	# W1334 §5.3 3b: a model with rows has its compiled rows document mib_rows/<model id>.json, read for the persona in force alone
	# (missing = that model out of force, said in omcid.json persona.base.table). The DIRECTORY is copied whole: lib_dist.py
	# writes it always, EMPTY while no model has rows, where an install glob would fail the build. Gate 2kw clause R.
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/mib_rows
	$(CP) $(PKG_BUILD_DIR)/build/mib_rows/. $(1)/usr/share/omci-ng/mib_rows/
	# every template, never one by name: a template the library names but the image lacks fails the WHOLE library (r680's
	# first image: g010g_r.ini missing -> no persona at all; gate 2kw, port_scoping/scripts/gate_persona_installed.py)
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/presets/persona/*.ini $(1)/usr/share/omci-ng/persona/
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/omci_ngd/files/omci_ngd.init $(1)/etc/init.d/omci_ngd
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/monitor/files/monitor.init $(1)/etc/init.d/monitor
ifdef CONFIG_TARGET_lantiq_prx300
	$(INSTALL_BIN) ./files/prx300/omcid.init $(1)/etc/init.d/omcid
	$(INSTALL_BIN) ./files/prx300/prx_console.init $(1)/etc/init.d/prx_console
	$(SED) 's/^START=21/START=12/' $(1)/etc/init.d/omci_ngd
	$(INSTALL_DIR) $(1)/etc/config $(1)/etc/mibs
	$(INSTALL_CONF) ./files/prx300/gpon.config $(1)/etc/config/gpon
	$(INSTALL_CONF) ./files/prx300/sfp_eeprom.config $(1)/etc/config/sfp_eeprom
	$(INSTALL_DATA) ./files/prx300/mibs/*.ini $(1)/etc/mibs/
	$(LN) prx300_1U.ini $(1)/etc/mibs/data_1g_8q_us1280_ds512.ini
	$(LN) prx300_1V.ini $(1)/etc/mibs/data_1v_8q.ini
endif
ifdef CONFIG_TARGET_cortina_saturn
	$(INSTALL_DIR) $(1)/etc/config $(1)/etc/mibs
	$(INSTALL_CONF) $(TOPDIR)/package/saturn/saturn-omcid/files/etc/config/gpon $(1)/etc/config/gpon
	$(INSTALL_CONF) ./files/prx300/sfp_eeprom.config $(1)/etc/config/sfp_eeprom
	$(INSTALL_DATA) ./files/prx300/mibs/*.ini $(1)/etc/mibs/
	$(LN) prx300_1U.ini $(1)/etc/mibs/data_1g_8q_us1280_ds512.ini
	$(LN) prx300_1V.ini $(1)/etc/mibs/data_1v_8q.ini
endif
	# TASKS #789 (W1337): the LLDP / MNDP announcements' service — an instance (`/usr/sbin/omng lldp_mndp run`, no link) only while
	# gpon.onu.lldp_mndp is 1 (off by default: no process); enabled like every service here, so a Save & Apply reaches its trigger
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/lldp_mndp/files/lldp_mndp.init $(1)/etc/init.d/lldp_mndp
	# W1451 FWC: the OLT image sink's service — an instance (`/usr/sbin/omng olt_image sink`) only while gpon.onu.olt_image_sink is
	# set (empty by default: no process); its ftp:// transport is busybox ftpput (CONFIG_BUSYBOX_CONFIG_FTPPUT: +680 B xz, measured)
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/olt_image/files/olt_image_sink.init $(1)/etc/init.d/olt_image_sink
	# W1025: THE way our shell scripts log (omng_say: the kernel log before logd starts, logger after) — sourced by the
	# uci-defaults below, gpon_config_migrate and luci-app-gpon's
	$(INSTALL_DIR) $(1)/lib/functions
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/common/files/omng_say.sh $(1)/lib/functions/omng_say.sh
	# W735 (user decision 2026-10-08): U-Boot reads the kernel at SCK 100 MHz, with a stock-speed retry only after a failed bootm —
	# W1453 BD (owner 2026-12-05): U-Boot's key wait 1 s where the env holds the stock 3 — both in ONE env batch by
	# `config_onu uboot_defaults`, ONCE per image (uci-defaults; a RAM boot writes nothing; an env it does not know is refused)
	$(INSTALL_DIR) $(1)/etc/uci-defaults
ifdef CONFIG_TARGET_lantiq_falcon
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/config_onu/files/95_uboot_sf_fast $(1)/etc/uci-defaults/95_uboot_sf_fast
endif
	# W922 (TASKS #657 D2 step 4): /etc/config/gpon's retired gpon.ploam.nPassword (its vendor default is config_onu's constant; a
	# non-default value the boot used moves into gpon.onu.ploam_password) — THE table, run once per image by its uci-defaults stub
	# and by `omng unit_env restore` after a restore
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/config_onu/files/96_gpon_config_migrate $(1)/etc/uci-defaults/96_gpon_config_migrate
	$(INSTALL_DIR) $(1)/usr/libexec/omci-ng
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/config_onu/files/gpon_config_migrate $(1)/usr/libexec/omci-ng/gpon_config_migrate
	$(INSTALL_DIR) $(1)/usr/share/omci-ng
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/SOURCE $(1)/usr/share/omci-ng/SOURCE
	# the status schema: the rule of the logger's stripper (libomng_strip, linked into pon_watch, compiles it at start) — the
	# release build's compact copy (W1441 part FL: build/status_schema_v1.json, src/common/schema_dist.py; the same document)
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/build/status_schema_v1.json $(1)/usr/share/omci-ng/status_schema_v1.json
	# /etc/omci-ng/ — the unit's own state (olt_type, sfp_a0_original, cred_change.state, the agent's trials, the unit_env
	# snapshot …) — is kept across sysupgrade. (The ISP rules — rules.d, /etc/config/omci_rules, the user dir's README — left
	# with the rules engine, TASKS #672 Part 2.)
	$(INSTALL_DIR) $(1)/lib/upgrade/keep.d
	echo /etc/omci-ng/ > $(1)/lib/upgrade/keep.d/omci-ng
ifdef CONFIG_TARGET_lantiq_falcon
	# W841 (TASKS #639): the unit snapshot /etc/omci-ng/unit_env.snapshot (the copy of the U-Boot env a backup carries; the
	# env writers of omng keep it current) — refreshed at every boot (S98) and by sysupgrade before every backup it builds;
	# /lib/upgrade/unit_env.sh holds that sysupgrade_init_conffiles hook; the restore is platform.sh's platform_restore_backup
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/unit_env/files/unit_env.init $(1)/etc/init.d/unit_env
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/unit_env/files/unit_env-upgrade.sh $(1)/lib/upgrade/unit_env.sh
	# W844 (TASKS #637): the reset to defaults' second half — `omng unit_env reset --preinit` after the failsafe window and
	# BEFORE 80_mount_root (lexical order of /lib/preinit): with a committed marker for this slot it writes the reset's boot
	# loader settings in one transaction, erases rootfs_data and removes the marker; without one it returns at once
	$(INSTALL_DIR) $(1)/lib/preinit
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/unit_env/files/unit_env-preinit.sh $(1)/lib/preinit/79_unit_env_reset
	# W950: the image0 / image1 boundary's shrink, second half — `omng flash_map preinit` before 80_mount_root (and before
	# 79_unit_env_reset: "79_f" sorts first): with a pending pp_layout marker it carries the settings into the new layout's overlay;
	# without one it returns after one read of the env
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/flash_map/files/flash_map-preinit.sh $(1)/lib/preinit/79_flash_layout
endif
	# OLT firmware guard (#485): FIRST in omcid's PATH only (gpon-stack-config omcid.sh). With gpon.onu.olt_fw_guard not '0'
	# (default), an OLT-pushed software image is never written (mtd) nor committed (fw_setenv); src/fwguard/files/common.sh.
	$(INSTALL_DIR) $(1)/usr/libexec/omci-ng/guard
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/fwguard/files/common.sh $(1)/usr/libexec/omci-ng/guard/common.sh
	$(INSTALL_BIN) $(foreach b,mtd fw_setenv fw_printenv,$(PKG_BUILD_DIR)/src/fwguard/files/$(b)) $(1)/usr/libexec/omci-ng/guard/
	# TASKS #734 (W1199): `omng profile` (export / import / list / remove of the owner's ONT profile) is an applet of omng too: no
	# link; rpcd luci.gpon and agent.uc run /usr/sbin/omng profile
	# TASKS #669 (W947): the agent API — `omng agent` (an applet of omng: no link), its guide (`omng agent help`, the logger's README
	# §13, the LuCI page), its switch /etc/config/omci_agent (OFF by default; a conffile) and the revert timer's service (a procd
	# instance only while a trial is open). The write verbs and the HTTP door are Package/omci-utils-ng-assist's (ucode).
	# (W971: W947 landed these lines in 44929c0c and W941's bcc81e6c, written from an older copy of this file, removed them — r666
	# shipped `omng agent` with no guide; gate 2kj now asserts each of these files reaches the rootfs)
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/agent
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/agent/GUIDE.md $(1)/usr/share/omci-ng/agent/GUIDE.md
	$(INSTALL_DIR) $(1)/etc/config $(1)/etc/init.d
	$(INSTALL_CONF) $(PKG_BUILD_DIR)/src/agent/files/omci_agent.config $(1)/etc/config/omci_agent
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/agent/files/omci_agent.init $(1)/etc/init.d/omci_agent
	# (the Connection Assistant, the MIB viewer, qos_prov and kb: Package/omci-utils-ng-assist, W892)
endef

define Package/omci-utils-ng/conffiles
/etc/config/omci_agent
ifdef CONFIG_TARGET_lantiq_prx300
/etc/config/sfp_eeprom
endif
ifdef CONFIG_TARGET_cortina_saturn
/etc/config/gpon
/etc/config/sfp_eeprom
endif
endef

define Package/omci-utils-ng-assist/install
	# W892: the files below were Package/omci-utils-ng's until TASKS #657 A5 (same paths, same modes)
	$(INSTALL_DIR) $(1)/usr/bin
	# Connection Assistant (#486; port_scoping/isp_compat/DESIGN_COMPAT_ASSISTANT.md): the diagnoser + fixes (P3), ucode, run on
	# demand by LuCI (luci.gpon, which keeps them loaded) and from the shell (omci_assist); mem_admit.uc: the on-demand tools'
	# memory rule (omci_assist and omci_mib load it first). TASKS #672: the service model (model.uc, model_load.uc, omci_model),
	# the engine (engine.uc), the provider profiles (profiles.uc) and the per-OLT memory (memory.uc) are deleted
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/assist
	$(INSTALL_DATA) $(foreach f,assist/diagnose.uc assist/fixes.uc assist/mem_admit.uc,$(PKG_BUILD_DIR)/src/$(f)) $(1)/usr/share/omci-ng/assist/
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/assist/omci_assist.uc $(1)/usr/bin/omci_assist
	# the MIB viewer's producer (#520; port_scoping/omci_utils/MIB_JSON_SCHEMA.md): mib.uc (omcid's API client, reader and parser,
	# omcid's own ME table me751.json), run on demand by LuCI's MIB page (luci.gpon mib_get / mib_refresh start
	# `omci_mib --build` in the background) and from the shell (omci_mib, or `omng mib`: the applet execs it)
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/mib/mib.uc $(PKG_BUILD_DIR)/src/mib/me751.json $(1)/usr/share/omci-ng/assist/
	# E4 (W676): the ONE knowledge base of makers (vendor ids -> names, the vendor ME classes they own) and its reader, beside the
	# assistant: diagnose.uc and rpcd's luci.gpon read it
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/kb/kb.uc $(PKG_BUILD_DIR)/build/kb.json $(1)/usr/share/omci-ng/assist/
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/mib/omci_mib.uc $(1)/usr/bin/omci_mib
	# #531 (W764): which provider limit (OMCI traffic descriptor, ME 280) programmed which shaper / meter — qos_prov.uc joins
	# mib.json with `omng qos_hw` by omcid's own rule (option 2 = the GEM port's meter); rpcd luci.gpon qos_prov_get, and the shell
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/qos_prov/qos_prov.uc $(1)/usr/share/omci-ng/assist/
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/qos_prov/omci_qos_prov.uc $(1)/usr/bin/omci_qos_prov
	# (W1189 §1.2, TASKS #734: the provider-box identities are label devices of the ONE persona library above — the Connection
	# page's picker reads omcid's /var/run/omci-ng/library.json through rpcd luci.gpon profile_library; no second file)
	# (the provider PROFILES, /usr/share/omci-ng/profiles.d, left with the rules engine: TASKS #672 Part 2)
	# TASKS #669 (W947): the agent API's write verbs (agent.uc: try / confirm / revert / extend / do / run, through fixes.uc's
	# rails above) and its HTTP door: rpcd's ucode object omci.agent (every method runs `omng agent <verb> --json`) + its ACL group
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/agent $(1)/usr/share/rpcd/ucode $(1)/usr/share/rpcd/acl.d
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/agent/agent.uc $(1)/usr/share/omci-ng/agent/agent.uc
	# W1440 part TU: a bounded trial's evidence collector, loaded by agent.uc from beside it (try --bounded is refused without it)
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/agent/trial_collect.uc $(1)/usr/share/omci-ng/agent/trial_collect.uc
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/agent/rpcd/omci.agent $(1)/usr/share/rpcd/ucode/omci.agent
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/agent/rpcd/omci-agent.json $(1)/usr/share/rpcd/acl.d/omci-agent.json
endef

# W891 (TASKS #657): the personal-data stripper as a LIBRARY for the logger (gpon-pon-watch links it to strip each status
# document in process — W886 R5): omng_strip.h + libomng_strip.a (`make release` builds it: src/common/tool.mk; one object whose
# only globals are the omng_strip_* API) into the staging dir. W1021: likewise lib/proc's proc_spawn, the one way our programs
# start a child (libomng_proc.a: one object whose only global is proc_spawn), with its header and the one it includes under
# usr/include/omng (the logger compiles with -I$(STAGING_DIR)/usr/include/omng and includes "proc/proc.h", the spelling
# omci-utils-ng's own code uses). TASKS #734 (W1197): profile_fields.h too — the identity fields and their classes, the logger's
# allow-list for the identity export it keeps without consent (a table, no code but one lookup). Nothing of it goes into the
# image by this package.
define Build/InstallDev
	$(INSTALL_DIR) $(1)/usr/include $(1)/usr/lib $(1)/usr/include/omng/proc $(1)/usr/include/omng/base
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/common/omng_strip.h $(PKG_BUILD_DIR)/src/common/omng_paths.h $(1)/usr/include/
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/common/profile_fields.h $(PKG_BUILD_DIR)/src/common/gpon_keys.h \
		$(PKG_BUILD_DIR)/src/common/omng_ident.h $(PKG_BUILD_DIR)/src/common/omng_report.h $(1)/usr/include/
	$(INSTALL_DATA) $(OMNG_OUT)/libomng_strip.a $(OMNG_OUT)/libomng_proc.a $(OMNG_OUT)/libomng_keys.a $(1)/usr/lib/
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/lib/proc/proc.h $(1)/usr/include/omng/proc/
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/lib/base/base.h $(1)/usr/include/omng/base/
endef

$(eval $(call BuildPackage,omci-utils-ng))
$(eval $(call BuildPackage,omci-utils-ng-assist))
