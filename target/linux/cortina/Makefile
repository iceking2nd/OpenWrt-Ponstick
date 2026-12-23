# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

BOARD:=cortina
BOARDNAME:=Cortina Access Saturn (CA8271S)
SUBTARGETS:=saturn
FEATURES:=erofs squashfs nand no-mips16

KERNEL_PATCHVER:=6.18

include $(INCLUDE_DIR)/target.mk

DEFAULT_PACKAGES := \
	base-files \
	busybox \
	ca-bundle \
	dropbear \
	i2c-tools \
	logd \
	luci-app-saturn-pon \
	mtd \
	netifd \
	procd \
	saturn-pon-ctl \
	saturn-pond \
	saturn-sdk \
	ubus \
	uci \
	uclient-fetch

$(eval $(call BuildTarget))
