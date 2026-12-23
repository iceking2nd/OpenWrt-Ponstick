#!/bin/sh
# Exercise the preinit code in a temporary tree. UBI and mount operations
# are mocks. Never call a device utility on the build machine.
set -eu
cd "$(dirname "$0")/../.."
base=$(mktemp -d)
trap 'rm -rf "$base"' EXIT
cd "$base"
mkdir overlay ubi0 ubi0_0 mtd8 ram
sed -n '1,/^# DEVTMPFS/{ /^# DEVTMPFS/!p; }' "$OLDPWD/target/linux/cortina/base-files/lib/preinit/79_saturn_overlay" |
	sed -e 's|/bin/umount|fake_umount|g;s|/bin/mount|fake_mount|g;s|/usr/sbin/ubi|fake_ubi|g' \
	    -e 's|/dev/console|console|g;s|/dev/ubi0|mock-ubi0|g;s|/sys/class/ubi/||g;s|/sys/class/mtd/||g' \
	    -e 's|/proc/self/||g;s|/proc/||g;s|/tmp/config_restore|ram/config_restore|g;s|/overlay/|overlay/|g' >functions
if sed 's@/dev/mtdblock@rootdev@g' functions | grep -Eq '/(dev|sys|proc)/|/s?bin/'; then exit 1; fi
. ./functions
sync() { :; }
saturn_ubi_node() { test "$1" = ubi0; }
fake_umount() { test "$1" = /overlay && echo unmount >>events; }
fake_ubirmvol() {
	test "$*" = 'mock-ubi0 -N rootfs_data' || exit 1
	test "$(tail -1 events)" = unmount || exit 1
	echo remove >>events
	mv overlay "previous.$(wc -l <events)"
}
fake_ubimkvol() {
	test "$*" = 'mock-ubi0 -n 0 -N rootfs_data -m' || exit 1
	echo create >>events
	mkdir overlay
}
fake_mount() {
	test "$*" = '-t ubifs -o noatime ubi0:rootfs_data /overlay' || exit 1
	echo mount >>events
	test "$fail" = 0
}
echo 8 >ubi0/mtd_num
echo 1 >ubi0/volumes_count
echo 0 >ubi0_0/corrupted
echo dynamic >ubi0_0/type
echo rootfs_data >ubi0_0/name
echo Userdata >mtd8/name
echo 20971520 >mtd8/size
echo 'ubi0:rootfs_data /overlay ubifs rw,noatime 0 0' >mounts
echo '11 22 31:7 / / ro - erofs /dev/root ro' >mountinfo
echo root=/dev/mtdblock4 >cmdline
pending=overlay/saturn-pending
fail=0
prepare() {
	mkdir -p "$pending/upper/etc/config"
	echo 7 >"$pending/root"
	echo preserved >"$pending/upper/etc/config/network"
	touch overlay/stale
}
prepare
tar -czf "$pending/sysupgrade.tgz" -C "$pending/upper" etc
echo incorrect >"$pending/sha256"
saturn_apply_upgrade rootfs_data
test ! -e events
echo root=/dev/mtdblock7 >cmdline
if saturn_apply_upgrade rootfs_data; then exit 1; fi
test ! -e events
sha256sum "$pending/sysupgrade.tgz" | cut -d' ' -f1 >"$pending/sha256"
echo 2 >ubi0/volumes_count
if saturn_recreate_data; then exit 1; fi
test ! -e events
echo 1 >ubi0/volumes_count
saturn_apply_upgrade rootfs_data
test "$(cat events)" = "$(printf 'unmount\nremove\ncreate\nmount')"
test ! -e overlay/stale
grep -qx preserved overlay/openwrt_upper/etc/config/network
grep -q 'config_restore: rootfs_data restored' console
saturn_apply_upgrade rootfs_data
test "$(wc -l <events)" = 4
prepare
rm "$pending/upper/etc/config/network"
saturn_apply_upgrade rootfs_data
test ! -e overlay/openwrt_upper/etc/config/network
test ! -e overlay/stale
prepare
saturn_apply_upgrade userdata
test -e overlay/stale
test "$(wc -l <events)" = 8
prepare
fail=1
saturn_apply_upgrade rootfs_data
grep -qx preserved "$saturn_ram_overlay/upper/etc/config/network"
grep -q 'FAILED' console
echo 'config_restore: verified backup, clean upgrade, single rebuild, wrong slot, legacy and recovery passed'
