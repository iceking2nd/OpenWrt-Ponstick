# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

LUCI_TITLE:=Cortina Saturn (CA8271S) XGS-PON / 10G-EPON Status & Configuration
LUCI_DESCRIPTION:=LuCI overview optical/PON card and XGS-PON / XG-PON / GPON / 10G-EPON configuration page for Nokia XS-010S-Q (CA8271S).
LUCI_DEPENDS:=+luci-base +saturn-pon-ctl +rpcd-mod-ucode +ucode-mod-fs
LUCI_PKGARCH:=all

include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
