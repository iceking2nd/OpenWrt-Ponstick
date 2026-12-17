# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=saturn-pon-ctl
PKG_VERSION:=1.0
PKG_RELEASE:=1

include $(INCLUDE_DIR)/package.mk

define Package/saturn-pon-ctl
  SECTION:=utils
  CATEGORY:=Utilities
  TITLE:=Cortina Saturn (CA8271S) PON / 10G-EPON & DDM status CLI
  DEPENDS:=@TARGET_cortina_saturn +saturn-sdk
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) -Wall -Wextra \
		$(PKG_BUILD_DIR)/saturn_pon_ctl.c \
		-o $(PKG_BUILD_DIR)/saturn-pon-ctl -ldl -lm
endef

define Package/saturn-pon-ctl/install
	$(INSTALL_DIR) $(1)/usr/bin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/saturn-pon-ctl $(1)/usr/bin/saturn-pon-ctl
endef

$(eval $(call BuildPackage,saturn-pon-ctl))
