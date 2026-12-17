# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/image.mk

KERNEL_LOADADDR := 0x80010000

define Image/Prepare
	python3 ../scripts/patch-taroko-tls.py $(TARGET_DIR)
endef

define Device/Default
  PROFILES := Default
  KERNEL_NAME := vmlinux.elf
  KERNEL := kernel-bin
  FILESYSTEMS := squashfs
  IMAGES := rootfs.bin
  IMAGE/rootfs.bin := append-rootfs | pad-to 128k
endef

define Device/nokia_xs-010s-q
  DEVICE_VENDOR := Nokia
  DEVICE_MODEL := XS-010S-Q (Cortina Saturn CA8271S)
  SUPPORTED_DEVICES := nokia,xs-010s-q rtk,sheipa
  DEVICE_PACKAGES := saturn-omcid saturn-epon-oam
endef
TARGET_DEVICES += nokia_xs-010s-q

$(eval $(call BuildImage))
