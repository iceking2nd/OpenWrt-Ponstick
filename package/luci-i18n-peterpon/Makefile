# luci-i18n-peterpon — the web interface's translation into ONE language as ONE package (TASKS #713, W1146; user 2026-11-07).
#
# The image ships English only. For every LuCI language the .config builds (CONFIG_LUCI_LANG_<lang>, the same switch every stock
# luci-i18n-<app>-<lang> package follows) this Makefile makes luci-i18n-peterpon-<lc> (lc = LuCI's code: ru, pt, zh-cn, pt-br …):
# every catalogue the IMAGE ships in that language — LuCI's base, firewall, package manager, watchcat, our footstrap and gpon
# today; never a typed list: catalogues.awk reads them from the build's own package metadata (tmp/.packageinfo: the stock
# translation packages luci.mk defines, whose app the .config puts in the image) — compiled with po2lmo from the same .po files
# luci.mk's LuciTranslation compiles, so each .lmo is byte-equal to the stock package's. It registers the language in
# luci.languages with the stock line (/etc/uci-defaults/luci-i18n-peterpon-<lc>: `uci set luci.languages.<lc_>='<name>'`, run
# and deleted by default_postinst, as for every luci-i18n package), and it declares apk `replaces` for those stock packages
# (include/package-pack.mk Package/<name>/REPLACES, W1146), so installing it over a stock luci-i18n-base-<lc> takes their files.
# Signed by the build key like every package (CONFIG_SIGN_EACH_PACKAGE).
#
# On the unit: System → Software → Upload Package (luci-app-package-manager) or `apk add FILE`; removed there or with `apk del`.
# A firmware upgrade drops it, as it drops every installed package (stock behaviour — the new build's texts may have changed).
# The version is the build's label (bless.sh exports PETERPON_LABEL: r679 -> 679, r678b -> 678b; any other build: 0).
# Gate: port_scoping/scripts/lang_pack.py (check / config-check = gate 2hz; boxtest = the luci suite's lang_pack_boxtest).

include $(TOPDIR)/rules.mk

PKG_NAME:=luci-i18n-peterpon
# the version is the release label's number (rNNN -> NNN), from the label's one home; a tree without it builds version 0
-include $(TOPDIR)/package/gpon/omci-utils-ng/peterpon_release.mk
PETERPON_LABEL ?= dev
PKG_VERSION:=$(or $(shell echo '$(PETERPON_LABEL)' | sed -n 's/^r\([0-9][0-9]*[a-z]\{0,1\}\)$$/\1/p'),0)
PKG_RELEASE:=1
PKG_LICENSE:=Apache-2.0
PKG_MAINTAINER:=MA5671A OpenWrt port
PKG_BUILD_DEPENDS:=luci-base/host

include $(INCLUDE_DIR)/package.mk

# LuCI's languages and codes, from luci.mk (LUCI_LANG.<po dir> = its name, LUCI_LC_ALIAS.<po dir> = its LuCI code when it differs)
PP_LUCI_MK:=$(TOPDIR)/feeds/luci/luci.mk
PP_LANGS:=$(shell sed -n 's/^LUCI_LANG\.\([A-Za-z_]*\)=.*/\1/p' $(PP_LUCI_MK))
PP_ALIASES:=$(shell sed -n 's/^LUCI_LC_ALIAS\.\([A-Za-z_]*\)=\([^ ]*\).*/\1=\2/p' $(PP_LUCI_MK))
pp_lc=$(or $(patsubst $(1)=%,%,$(filter $(1)=%,$(PP_ALIASES))),$(1))
pp_name=$(shell sed -n 's/^LUCI_LANG\.$(1)=//p' $(PP_LUCI_MK))
PP_CATS:=$(PKG_BUILD_DIR)/catalogues.txt
# the stock packages one language's package replaces: read when it is packed (after Build/Compile wrote PP_CATS)
pp_replaces=$(shell awk -v l='$(1)' '$$1 == l { print $$2 }' $(PP_CATS) 2>/dev/null)

# the catalogues of one language into a package's i18n dir, as luci.mk's LuciTranslation compiles them
# 1: the package's install dir  2: po language dir  3: LuCI code
define pp_install_lmo
	awk -v l='$(2)' '$$$$1 == l { print $$$$3 }' $(PP_CATS) | while read -r src; do \
		for po in $(TOPDIR)/$$$$src/po/$(2)/*.po; do \
			[ -f "$$$$po" ] || continue; \
			b=$$$${po##*/}; po2lmo "$$$$po" $(1)/usr/lib/lua/luci/i18n/$$$${b%.po}.$(3).lmo || exit 1; \
		done; \
	done
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Build/Configure
endef

define Build/Compile
	awk -f ./catalogues.awk $(TOPDIR)/.config $(TMP_DIR)/.packageinfo | LC_ALL=C sort > $(PP_CATS).tmp
	[ -s $(PP_CATS).tmp ] || { echo "luci-i18n-peterpon: no stock translation package of an app in the image (tmp/.packageinfo)" >&2; exit 1; }
	mv -f $(PP_CATS).tmp $(PP_CATS)
endef

# 1: po language dir (ru, zh_Hans, pt_BR …)  2: LuCI code (ru, zh-cn, pt-br …)
define PeterponTranslation
  define Package/luci-i18n-peterpon-$(2)
    SECTION:=luci
    CATEGORY:=LuCI
    TITLE:=Peter-Pon web interface - $(2) translation (every catalogue)
    HIDDEN:=1
    DEFAULT:=m if LUCI_LANG_$(1)
    DEPENDS:=luci-base
    PKGARCH:=all
  endef

  define Package/luci-i18n-peterpon-$(2)/description
    The whole web interface of this firmware in $(call pp_name,$(1)): every catalogue the image ships in that language, in one
    package. It takes over the files of the per-application luci-i18n-*-$(2) packages.
  endef

  Package/luci-i18n-peterpon-$(2)/REPLACES = $$(call pp_replaces,$(1))
  # stored, not compressed: the release archive compresses every language together, and once with the copy add-languages carries
  Package/luci-i18n-peterpon-$(2)/COMPRESSION := none

  define Package/luci-i18n-peterpon-$(2)/install
	$$(INSTALL_DIR) $$(1)/etc/uci-defaults $$(1)/usr/lib/lua/luci/i18n
	echo "uci set luci.languages.$(subst -,_,$(2))='$(call pp_name,$(1))'; uci commit luci" \
		> $$(1)/etc/uci-defaults/luci-i18n-peterpon-$(2)
	$$(call pp_install_lmo,$$(1),$(1),$(2))
	ls $$(1)/usr/lib/lua/luci/i18n/*.$(2).lmo >/dev/null
  endef
endef

$(foreach l,$(PP_LANGS),$(eval $(call PeterponTranslation,$(l),$(call pp_lc,$(l)))))
$(foreach l,$(PP_LANGS),$(eval $(call BuildPackage,luci-i18n-peterpon-$(call pp_lc,$(l)))))
