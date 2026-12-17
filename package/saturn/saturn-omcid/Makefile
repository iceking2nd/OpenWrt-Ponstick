# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=saturn-omcid
PKG_VERSION:=1.0
PKG_RELEASE:=1

OMCI_NG_SRC:=$(TOPDIR)/package/gpon/omci-utils-ng/src
OMCI_NG_MIBS:=$(TOPDIR)/package/gpon/omci-utils-ng/files/prx300/mibs
PKG_FILE_DEPENDS:=$(OMCI_NG_SRC)/Makefile $(OMCI_NG_SRC)/lib $(OMCI_NG_SRC)/src
PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)

include $(INCLUDE_DIR)/package.mk

define Package/saturn-omcid
  SECTION:=net
  CATEGORY:=Network
  TITLE:=Peter-Pon OMCI daemon (omcid) with Cortina Saturn (CA8271S) hardware backend
  DEPENDS:=@TARGET_cortina_saturn +saturn-sdk +libuci +libubus +libubox +ubus +libnl-core
endef

define Package/saturn-omcid/conffiles
/etc/config/gpon
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) $(OMCI_NG_SRC)/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	STAGING_DIR="$(STAGING_DIR)" \
	$(MAKE) -C $(PKG_BUILD_DIR) build/mips/omcid \
		TOOLCHAIN="$(TOOLCHAIN_DIR)" \
		TARGET_STAGING="$(STAGING_DIR)" \
		CROSS="$(TARGET_CROSS)" \
		ARCHFLAGS="-march=mips1 -mtune=mips1 -mno-mips16 -msoft-float -EL -mabi=32" \
		LTO=0
endef

define Package/saturn-omcid/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/build/mips/omcid $(1)/usr/sbin/omcid
	$(INSTALL_DIR) $(1)/etc/mibs
	$(INSTALL_DATA) $(OMCI_NG_MIBS)/prx300_1V.ini $(1)/etc/mibs/prx300_1V.ini
	$(INSTALL_DATA) $(OMCI_NG_MIBS)/prx300_1U.ini $(1)/etc/mibs/prx300_1U.ini
	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_CONF) ./files/etc/config/gpon $(1)/etc/config/gpon
endef

$(eval $(call BuildPackage,saturn-omcid))
