#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run from the OpenWrt root with a built ...-sysupgrade.bin.
set -e
image=${1:?expected sysupgrade.bin}
PATH="$PWD/staging_dir/host/bin:$PATH"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
lib=target/linux/cortina/base-files/lib
mkdir -p "$tmp/overlay" "$tmp/etc"
sed -e "s|/sys/class/mtd|$tmp|g;s|/tmp/sysinfo|$tmp|g;s|/proc/self/|$tmp/|g;s|/proc/|$tmp/|g" \
    -e "s|/dev/mtd|$tmp/mtd|g;s|$tmp/mtdblock|/dev/mtdblock|g;s|/overlay/|$tmp/overlay/|g" \
    "$lib/upgrade/platform.sh" >"$tmp/platform"
sed -n '/^saturn_apply_upgrade()/,/^}/p' "$lib/preinit/79_saturn_overlay" |
	sed "s|/overlay/|$tmp/overlay/|g;s|/proc/|$tmp/|g" >>"$tmp/platform"
. "$tmp/platform"
echo rtk,sheipa >"$tmp/board_name"
echo 'ubi0:Intelligent /overlay ubifs rw,noatime 0 0' >"$tmp/mounts"
echo keep >"$tmp/etc/test"
tar czf "$tmp/config.tgz" -C "$tmp" etc
while read -r id name offset size; do
	dir="$tmp/mtd$id"
	mkdir "$dir"
	echo "$name" >"$dir/name"
	echo "$offset" >"$dir/offset"
	echo "$size" >"$dir/size"
	echo 131072 >"$dir/erasesize"
	echo 0 >"$dir/bad_blocks"
	printf '\320\015\376\355' >"${dir}ro"
done <<EOF
2 DtbA 5242880 1048576
3 KernelA 6291456 6291456
4 RootfsA 12582912 41943040
5 DtbB 54525952 1048576
6 KernelB 55574528 6291456
7 RootfsB 61865984 41943040
EOF
sync() { :; }
mtd() {
	case "$2" in
		erase) [ "$3" = "$tmp/mtd$expected_k" ] && : >"${3}ro" ;;
		write)
			case "$4" in "$tmp/mtd$expected_k"|"$tmp/mtd$expected_r") ;; *) return 1 ;; esac
			cat >"${4}ro"
			if [ "$corrupt" = 1 ]; then : >"${4}ro"; fi ;;
		*) return 1 ;;
	esac
}
boot() {
	echo "root=/dev/mtdblock$1 rootfstype=squashfs" >"$tmp/cmdline"
	echo "11 22 31:$1 / /mnt/rom ro - squashfs /dev/root ro" >"$tmp/mountinfo"
}
reject() { if "$@"; then echo "unexpected success: $*" >&2; exit 1; fi; }
upper=$tmp/overlay/openwrt_upper
for active in 4 7; do
	if [ "$active" = 7 ]; then sed -i s/Intelligent/rootfs_data/ "$tmp/mounts"; fi
	boot "$active"
	expected_r=$((11-active))
	expected_k=$((expected_r-1))
	UPGRADE_BACKUP=
	if [ "$active" = 4 ]; then UPGRADE_BACKUP=$tmp/config.tgz; fi
	mkdir -p "$upper" "$tmp/overlay/openwrt_work"
	touch "$upper/legacy"
	echo 1 >"$tmp/mtd$expected_r/bad_blocks"
	reject saturn_target
	echo 0 >"$tmp/mtd$expected_r/bad_blocks"
	corrupt=1
	reject saturn_upgrade "$image"
	test ! -s "$tmp/mtd${expected_k}ro"
	test ! -e "$tmp/overlay/saturn-pending"
	corrupt=0
	saturn_upgrade "$image"
	saturn_apply_upgrade
	test -e "$upper/legacy"
	boot "$expected_r"
	saturn_apply_upgrade
	saturn_apply_upgrade
	test ! -e "$upper/legacy"
	if [ "$active" = 4 ]; then grep -qx keep "$upper/etc/test"; else test ! -e "$upper/etc/test"; fi
done
echo 'root=/dev/mtdblock7' >"$tmp/cmdline"
reject saturn_target
head -c 500000 "$image" >"$tmp/truncated"
reject saturn_validate "$tmp/truncated"
echo "Saturn shared overlay and A/B upgrade tests passed"
