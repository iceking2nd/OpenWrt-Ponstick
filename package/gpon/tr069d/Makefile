# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_NAME:=tr069d
PKG_VERSION:=1.0
PKG_RELEASE:=3
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define Package/tr069d
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=Lightweight TR-069 (CWMP) client for SFP PON modules
  DEPENDS:=+libuci +libmbedtls
endef

define Package/tr069d/description
  Lightweight C TR-069/CWMP client tailored for SFP GPON/XG-PON/XGS-PON
  modules. Supports China Telecom/Unicom/Mobile ITMS provisioning,
  automatic VLAN table extraction and application to gpon.onu, optical
  telemetry reporting, ConnectionRequest (7547), and remote Reboot.
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(MAKE) -C $(PKG_BUILD_DIR) \
		CC="$(TARGET_CC)" \
		CFLAGS="$(TARGET_CFLAGS) -D_GNU_SOURCE -Wall -Wextra -std=gnu11 -DHAVE_UCI -DHAVE_MBEDTLS" \
		LDFLAGS="$(TARGET_LDFLAGS)" \
		LIBS="-luci -lmbedtls -lmbedx509 -lmbedcrypto"
endef

define Package/tr069d/conffiles
/etc/config/tr069
/etc/config/pon_voip
/etc/config/pon_alert
endef

define Package/tr069d/install
	$(INSTALL_DIR) $(1)/usr/sbin $(1)/etc/init.d $(1)/etc/config $(1)/etc/udhcpc.user.d
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/tr069d $(1)/usr/sbin/tr069d
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/vlan-probe $(1)/usr/sbin/vlan-probe
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/h248-sipd $(1)/usr/sbin/h248-sipd
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/voip-reg $(1)/usr/sbin/voip-reg
	$(INSTALL_BIN) ./files/tr069-ctl $(1)/usr/sbin/tr069-ctl
	$(INSTALL_BIN) ./files/pon-alert $(1)/usr/sbin/pon-alert
	$(INSTALL_BIN) ./files/tr069d.init $(1)/etc/init.d/tr069d
	$(INSTALL_BIN) ./files/vlan-auto.init $(1)/etc/init.d/vlan-auto
	$(INSTALL_BIN) ./files/pon-voip.init $(1)/etc/init.d/pon-voip
	$(INSTALL_BIN) ./files/pon-alert.init $(1)/etc/init.d/pon-alert
	$(INSTALL_BIN) ./files/tr069-opt43.sh $(1)/etc/udhcpc.user.d/tr069-opt43.sh
	$(INSTALL_BIN) ./files/pon-voip.sh $(1)/etc/udhcpc.user.d/pon-voip.sh
	$(INSTALL_CONF) ./files/tr069.config $(1)/etc/config/tr069
	$(INSTALL_CONF) ./files/pon_voip.config $(1)/etc/config/pon_voip
	$(INSTALL_CONF) ./files/pon_alert.config $(1)/etc/config/pon_alert
endef

$(eval $(call BuildPackage,tr069d))
