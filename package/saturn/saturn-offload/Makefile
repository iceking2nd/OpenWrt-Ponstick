# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=saturn-offload
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-or-later
SATURN_DRIVER:=$(TOPDIR)/target/linux/cortina/files-6.18/drivers/net/ethernet/cortina
PKG_FILE_DEPENDS:=$(wildcard $(SATURN_DRIVER)/ca_saturn*.h)

include $(INCLUDE_DIR)/package.mk

define KernelPackage/saturn-offload
  SUBMENU:=Network Devices
  TITLE:=Saturn XS-010S-Q PPPoE hardware forwarding
  DEPENDS:=@TARGET_cortina_saturn +kmod-nf-conntrack +kmod-pppoe
  FILES:=$(PKG_BUILD_DIR)/saturn_dq.ko $(PKG_BUILD_DIR)/saturn_live.ko
endef

define Build/Compile
	$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)" SATURN_DRIVER="$(SATURN_DRIVER)" modules
	test "$$$$($(TARGET_CROSS)objdump -r $(PKG_BUILD_DIR)/saturn_live.ko | \
		awk '$$$$2 == "R_MIPS_26" && $$$$3 == "__dev_queue_xmit" { n++ } END { print n+0 }')" = 1
endef

define KernelPackage/saturn-offload/install
	$(INSTALL_DIR) $(1)/etc/init.d $(1)/usr/libexec
	$(INSTALL_BIN) ./files/saturn-offload.init $(1)/etc/init.d/saturn-offload
	$(INSTALL_BIN) ./files/saturn-offload.sh $(1)/usr/libexec/saturn-offload
endef

$(eval $(call KernelPackage,saturn-offload))
