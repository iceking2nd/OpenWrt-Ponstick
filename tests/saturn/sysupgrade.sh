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
	fs=squashfs
	[ "$1" != 7 ] || fs=erofs
	echo "root=/dev/mtdblock$1 rootfstype=$fs" >"$tmp/cmdline"
	echo "11 22 31:$1 / /mnt/rom ro - $fs /dev/root ro" >"$tmp/mountinfo"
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

# Reproduce the interval between ubiattach and procd creating device nodes.
# Extract the pre-mount part only. No real device operations in this test.
sed -n '/^saturn_ubi_node()/,/^[[:space:]]*mkdir -p \/overlay$/p' "$lib/preinit/79_saturn_overlay" |
	sed -e '/mkdir -p/d' -e 's|/usr/sbin/ubirsvol|fake_resize|g;s|/usr/sbin/ubiattach|fake_attach|g' \
	    -e "s|/sys/class/ubi|$tmp/ubi|g;s|/dev/|$tmp/dev/|g;s|/proc/mtd|$tmp/mtd-list|g" >"$tmp/preinit"
echo '}' >>"$tmp/preinit"
. "$tmp/preinit"
fake_attach() { [ "$*" = "-m 8" ]; }
fake_resize() { echo "$*" >"$tmp/resized"; }
mknod() {
	case "$3:$5:$6" in
		"$tmp/dev/ubi0:253:0") touch "$3" ;;
		"$tmp/dev/ubi0_0:253:1") printf '%044d\227\000\000\000' 0 >"$3" ;;
		*) return 1 ;;
	esac
}
mkdir -p "$tmp/dev" "$tmp/ubi/ubi0" "$tmp/ubi/ubi0_0"
echo 'mtd8: 01400000 00020000 "Userdata"' >"$tmp/mtd-list"
echo 8 >"$tmp/ubi/ubi0/mtd_num"
echo 253:0 >"$tmp/ubi/ubi0/dev"
echo 253:1 >"$tmp/ubi/ubi0_0/dev"
echo rootfs_data >"$tmp/ubi/ubi0_0/name"
echo 69 >"$tmp/ubi/ubi0_0/reserved_ebs"
echo 67 >"$tmp/ubi/ubi0/avail_eraseblocks"
echo 2 >"$tmp/ubi/ubi0/volumes_count"
do_saturn_overlay
test ! -e "$tmp/resized"
echo 1 >"$tmp/ubi/ubi0/volumes_count"
do_saturn_overlay
test "$(cat "$tmp/resized")" = "$tmp/dev/ubi0 -n 0 -S 136"
rm "$tmp/resized"
echo 0 >"$tmp/ubi/ubi0/avail_eraseblocks"
do_saturn_overlay
test ! -e "$tmp/resized"
echo userdata >"$tmp/ubi/ubi0_0/name"
echo 12 >"$tmp/ubi/ubi0/avail_eraseblocks"
# Observe selected volume at the point where the real script would mount it.
sed -i '$i echo "$volume" >"$tmp/volume"' "$tmp/preinit"
. "$tmp/preinit"
do_saturn_overlay
test "$(cat "$tmp/volume")" = userdata
test ! -e "$tmp/resized"
sed -i s/rootfs_data/userdata/ "$tmp/mounts"
boot 4
saturn_target
test "$slot" = B
echo "Saturn delayed UBI nodes, expansion and Nokia userdata tests passed"
