# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=saturn-sdk
PKG_VERSION:=4.14.172
PKG_RELEASE:=1

include $(INCLUDE_DIR)/package.mk

define Package/saturn-sdk
  SECTION:=base
  CATEGORY:=Base system
  TITLE:=Cortina Saturn (CA8271S) stock kernel modules, SDK libs & config
  DEPENDS:=@TARGET_cortina_saturn +libpthread +librt +libnl-core
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Build/Compile
	true
endef

# Do not strip vendor .ko or .so blobs
STRIP:=:
RSTRIP:=:

define Package/saturn-sdk/install
	$(INSTALL_DIR) $(1)/lib/modules/4.14.172.saturn-sfpplus-r1.2.0.1
	$(INSTALL_DATA) ./files/lib/modules/saturn/*.ko $(1)/lib/modules/4.14.172.saturn-sfpplus-r1.2.0.1/
	$(INSTALL_DIR) $(1)/lib
	$(INSTALL_DATA) ./files/lib/libca-sdk.so $(1)/lib/
	$(INSTALL_DATA) ./files/lib/libca-plat-user.so $(1)/lib/
	$(INSTALL_DIR) $(1)/config/serdes
	$(INSTALL_DATA) ./files/config/default_scfg.txt $(1)/config/
	$(INSTALL_DATA) ./files/config/scfg.txt $(1)/config/
	$(INSTALL_DATA) ./files/config/serdes/* $(1)/config/serdes/
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/etc/init.d/saturn-sdk $(1)/etc/init.d/saturn-sdk
endef

$(eval $(call BuildPackage,saturn-sdk))
