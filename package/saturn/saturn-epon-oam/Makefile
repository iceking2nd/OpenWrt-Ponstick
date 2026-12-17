# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=saturn-epon-oam
PKG_VERSION:=1.0
PKG_RELEASE:=1

RSTRIP:=:

include $(INCLUDE_DIR)/package.mk

define Package/saturn-epon-oam
  SECTION:=net
  CATEGORY:=Network
  TITLE:=Cortina Saturn 10G-EPON/EPON OAM daemon (SIEPON-A DPoE & SIEPON-C CTC 3.0)
  DEPENDS:=@TARGET_cortina_saturn +saturn-sdk +libnl-core
endef

define Build/Compile
endef

define Package/saturn-epon-oam/install
	$(INSTALL_DIR) $(1)/usr/lib/saturn-epon
	$(INSTALL_BIN) ./files/usr/lib/saturn-epon/ca-app $(1)/usr/lib/saturn-epon/ca-app
	$(INSTALL_DATA) ./files/usr/lib/saturn-epon/libca-oam.so.1 $(1)/usr/lib/saturn-epon/libca-oam.so.1
	$(INSTALL_DATA) ./files/usr/lib/saturn-epon/libca-app.so $(1)/usr/lib/saturn-epon/libca-app.so
	$(INSTALL_DATA) ./files/usr/lib/saturn-epon/libca-mcast.so $(1)/usr/lib/saturn-epon/libca-mcast.so
	$(INSTALL_DATA) ./files/usr/lib/saturn-epon/libca-cli.so $(1)/usr/lib/saturn-epon/libca-cli.so
	$(INSTALL_DATA) ./files/usr/lib/saturn-epon/libomci.so $(1)/usr/lib/saturn-epon/libomci.so
	$(INSTALL_DATA) ./files/usr/lib/saturn-epon/libpcap.so.1 $(1)/usr/lib/saturn-epon/libpcap.so.1
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) ./files/usr/sbin/saturn-epon-oam $(1)/usr/sbin/saturn-epon-oam
endef

$(eval $(call BuildPackage,saturn-epon-oam))
