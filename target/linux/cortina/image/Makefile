# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/image.mk

# Match PRX126 compression while limiting decompression memory on Taroko.
EROFSCOMP := zstd,15
EROFS_PCLUSTERSIZE := 65536

KERNEL_LOADADDR := 0x80010000
KERNEL_ENTRY = $(shell awk '/ kernel_entry$$/ { print "0x"$$1 }' $(LINUX_DIR)/System.map 2>/dev/null)

define Image/Prepare
	# procd drops privileges before executing /sbin/ubusd.
	chmod 0755 $(TARGET_DIR)/sbin
	test -x $(TARGET_DIR)/sbin/ubusd
	python3 ../scripts/patch-taroko-tls.py $(TARGET_DIR)
endef

define Build/saturn-slots
	python3 ../scripts/saturn-slots.py $@ $(STAGING_DIR_HOST)/bin/lzma
endef

define Device/Default
  PROFILES := Default
  KERNEL_NAME := vmlinux
  KERNEL := kernel-bin | lzma | uImage lzma
  FILESYSTEMS := erofs squashfs
  IMAGES := rootfs.bin kernel-uImage.bin sysupgrade.bin
  IMAGE/rootfs.bin := append-rootfs | pad-to 128k
  IMAGE/kernel-uImage.bin := append-kernel
  IMAGE/sysupgrade.bin := sysupgrade-tar | saturn-slots | append-metadata
endef

define Device/nokia_xs-010s-q
  DEVICE_VENDOR := Cortina
  DEVICE_MODEL := Saturn CA8271S SFP+ (Nokia XS-010S-Q / CIG / Hisense)
  SUPPORTED_DEVICES := nokia,xs-010s-q rtk,sheipa
  DEVICE_PACKAGES := omci-utils-ng omci-utils-ng-assist gpon-pon-watch \
	luci-app-gpon luci-theme-footstrap libustream-mbedtls px5g-mbedtls \
	uboot-envtools saturn-pon-ctl saturn-pond \
	tr069d msd_lite saturn-epon-oam \
	ppp ppp-mod-pppoe odhcp6c kmod-ipt-offload kmod-ip6tables kmod-saturn-offload
endef
TARGET_DEVICES += nokia_xs-010s-q

define Device/nokia_xs-010x-q
  DEVICE_VENDOR := Nokia
  DEVICE_MODEL := XS-010X-Q (Cortina Saturn CA8271S + Marvell 88X3310 10G RJ45)
  SUPPORTED_DEVICES := nokia,xs-010x-q rtk,sheipa
  DEVICE_PACKAGES := omci-utils-ng omci-utils-ng-assist gpon-pon-watch \
	luci-app-gpon luci-theme-footstrap libustream-mbedtls px5g-mbedtls \
	uboot-envtools saturn-pon-ctl saturn-pond \
	tr069d msd_lite saturn-epon-oam \
	ppp ppp-mod-pppoe odhcp6c kmod-ipt-offload kmod-ip6tables kmod-saturn-offload
endef
TARGET_DEVICES += nokia_xs-010x-q

$(eval $(call BuildImage))
