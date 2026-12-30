# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=saturn-pond
PKG_VERSION:=1.0
PKG_RELEASE:=10

include $(INCLUDE_DIR)/package.mk

define Package/saturn-pond
  SECTION:=net
  CATEGORY:=Network
  TITLE:=Cortina Saturn (CA8271S) OMCI (GPON/XGPON/XGSPON) & 10G-EPON CTC OAM daemon
  DEPENDS:=@TARGET_cortina_saturn +saturn-sdk +libnl-core +libuci
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) -Wall -Wextra $(TARGET_LDFLAGS) \
		$(PKG_BUILD_DIR)/oamd.c $(PKG_BUILD_DIR)/oam.c $(PKG_BUILD_DIR)/ctc.c \
		$(PKG_BUILD_DIR)/dpoe.c -luci -o $(PKG_BUILD_DIR)/oamd
	$(TARGET_CC) $(TARGET_CFLAGS) -Wall -Wextra -pthread \
		$(PKG_BUILD_DIR)/saturn_pond.c \
		-o $(PKG_BUILD_DIR)/saturn-pond -ldl -lm
endef

define Package/saturn-pond/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/saturn-pond $(1)/usr/sbin/saturn-pond
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/oamd $(1)/usr/sbin/oamd
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/etc/init.d/saturn-pond $(1)/etc/init.d/saturn-pond
	$(INSTALL_BIN) ./files/etc/init.d/saturn-pon-rom $(1)/etc/init.d/saturn-pon-rom
	$(INSTALL_DIR) $(1)/usr/libexec
	$(INSTALL_BIN) ./files/usr/libexec/saturn-pon-rom $(1)/usr/libexec/saturn-pon-rom
endef

$(eval $(call BuildPackage,saturn-pond))
