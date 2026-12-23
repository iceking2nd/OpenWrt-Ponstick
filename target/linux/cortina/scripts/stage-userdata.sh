#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# One-time migration on the XS-010S-Q. Run explicitly from /tmp only after
# backing up all volumes and installing matching dual-layout A and B images.
# Supply the two saved Configuration volume hashes and the empty UBIFS hash.
set -eu
umask 077
cd /tmp
[ "$#" = 3 ]
for digest in "$@"; do
	[ "${#digest}" = 64 ]
	case "$digest" in *[!0-9a-f]*) exit 1 ;; esac
done
[ "$(cat /sys/class/ubi/ubi0/volumes_count)" = 3 ]
[ -s /overlay/openwrt_upper/etc/config/network ]
for tool in ubirmvol ubimkvol ubiupdatevol ubirename sha256sum hexdump cmp; do
	command -v "$tool" >/dev/null
done
[ "$(cat /sys/class/ubi/ubi0/mtd_num)" = 8 ]
[ "$(cat /sys/class/mtd/mtd8/name)" = Userdata ]
[ "$(cat /sys/class/mtd/mtd8/size)" = 20971520 ]
[ "$(cat /sys/class/ubi/ubi0/min_io_size)" = 2048 ]
[ "$(cat /sys/class/ubi/ubi0/eraseblock_size)" = 126976 ]
[ "$(cat /sys/class/ubi/ubi0/avail_eraseblocks)" = 0 ]
grep -q '^ubi0:Intelligent /overlay ubifs rw,' /proc/mounts
grep -q rootfs_data /rom/lib/preinit/79_saturn_overlay
[ ! -e /overlay/saturn-pending ]
check_vol() {
	[ "$(cat /sys/class/ubi/ubi0_$1/name)" = "$2" ]
	[ "$(cat /sys/class/ubi/ubi0_$1/reserved_ebs)" = "$3" ]
	[ "$(cat /sys/class/ubi/ubi0_$1/corrupted)" = 0 ]
}
check_vol 0 ConfigurationA 67
check_vol 1 ConfigurationB 17
check_vol 2 Intelligent 67
[ "$(hexdump -s32 -n16 -e '4/4 "%08x"' empty.ubifs)" = 000008000001f0000000000d00000097 ]
printf '%s  %s\n' "$1" /dev/ubi0_0 "$2" /dev/ubi0_1 "$3" empty.ubifs | sha256sum -c -
mkdir /tmp/saturn-copy
ubirmvol /dev/ubi0 -N ConfigurationB
ubirmvol /dev/ubi0 -N ConfigurationA
free="$(cat /sys/class/ubi/ubi0/avail_eraseblocks)"
[ "$free" -ge 67 ] && [ "$free" -le 84 ] || exit 1
ubimkvol /dev/ubi0 -n 0 -N saturn-stage -m
check_vol 0 saturn-stage "$free"
ubiupdatevol /dev/ubi0_0 empty.ubifs
mount -t ubifs ubi0:saturn-stage /tmp/saturn-copy
trap 'umount /tmp/saturn-copy' EXIT
src=/overlay/openwrt_upper
dst=/tmp/saturn-copy/openwrt_upper
mkdir /tmp/saturn-copy/openwrt_work
cp -a "$src" "$dst"
sync
# Compare all regular files while keeping the old UBIFS untouched.
(cd "$src"; find . -type f -exec sha256sum '{}' ';') >/tmp/saturn-copy.sha256
[ -s /tmp/saturn-copy.sha256 ]
(cd "$dst"; sha256sum -c /tmp/saturn-copy.sha256 >/dev/null)
cmp "$src/etc/config/network" "$dst/etc/config/network"
# Only the inactive copy can be cleaned without overlay whiteouts.
awk 'length($1)==64 && $1~/^[0-9a-f]+$/ {print $1,$2}' /rom/usr/libexec/saturn-pon-rom |
while read -r hash path; do
	case "$path" in
		/usr/sbin/omcid|/usr/sbin/saturn-pond|/usr/bin/saturn-pon-ctl|/etc/init.d/saturn-pond) ;;
		*) continue ;;
	esac
	[ -f "$dst$path" ] && [ -x "/rom$path" ] || continue
	[ "$(sha256sum "$dst$path" | cut -d' ' -f1)" = "$hash" ] || continue
	rm "$dst$path"
done
for path in /etc/init.d/saturn-pon-rom /usr/libexec/saturn-pon-rom; do
	if cmp -s "$dst$path" "/rom$path"; then rm "$dst$path"; fi
done
sync
umount /tmp/saturn-copy
trap - EXIT
ubirename /dev/ubi0 saturn-stage rootfs_data
check_vol 0 rootfs_data "$free"
sync
echo 'Reboot and verify rootfs_data before retiring Intelligent.'
